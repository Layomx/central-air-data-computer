/* Automated verification of the air-data calculations and sensor integration. */

#include "airdata.h"
#include "test_framework.h"

#include <stdio.h>

#define ARRAY_COUNT(array) (sizeof(array) / sizeof((array)[0]))

/* Mach inversion stops at a pressure-ratio residual of 1e-6. Around and
 * above Mach 1 the ratio increases by more than 2 per unit Mach. */
static const double mach_tolerance = 1e-6;

/* These cases compare altitude at metre resolution across the two ISA layers. */
static const double altitude_tolerance_m = 0.5;

static void test_mach_inversion(TestContext *ctx)
{
    const double static_pressure = 101325.0;
    const double machs[] = {0.0, 0.3, 0.5, 0.8, 0.9, 1.0, 1.2, 1.5, 2.0, 2.34};

    for (size_t i = 0; i < ARRAY_COUNT(machs); i++) {
        double total_pressure = sensors_calc_total_pressure(static_pressure, machs[i]);
        char label[96];
        snprintf(label, sizeof(label), "sensor-to-airdata round trip at Mach %.2f", machs[i]);
        TEST_CHECK_NEAR(ctx, "AIR-RT-MACH", airdata_calc_mach(total_pressure, static_pressure),
                        machs[i], mach_tolerance, label);
    }

    /* Ideal-gas isentropic ratios and normal-shock/isentropic ratios,
     * evaluated independently of the simulator and rounded to 10 decimals. */
    const struct {
        double mach;
        double ratio;
    } references[] = {
        {0.30, 1.0644302862}, {0.80, 1.5243400096}, {1.00, 1.8929291587},
        {1.50, 3.4132747634}, {2.00, 5.6404408128}, {2.34, 7.5318520813}
    };

    for (size_t i = 0; i < ARRAY_COUNT(references); i++) {
        char label[96];
        snprintf(label, sizeof(label), "Mach inversion at independent Pt/Ps %.10f",
                 references[i].ratio);
        TEST_CHECK_NEAR(ctx, "AIR-REF-MACH",
                        airdata_calc_mach(static_pressure * references[i].ratio, static_pressure),
                        references[i].mach, mach_tolerance, label);
    }
}

static void test_altitude_inversion(TestContext *ctx)
{
    const double altitudes[] = {0, 500, 2000, 5000, 9144, 11000, 12000, 15000, 18288};
    for (size_t i = 0; i < ARRAY_COUNT(altitudes); i++) {
        char label[96];
        snprintf(label, sizeof(label), "atmosphere-to-airdata round trip at %.0f m", altitudes[i]);
        TEST_CHECK_NEAR(ctx, "AIR-RT-ALT",
                        airdata_calc_altitude(atmosphere_pressure(altitudes[i])),
                        altitudes[i], altitude_tolerance_m, label);
    }

    /* U.S. Standard Atmosphere hydrostatic pressures at geopotential heights. */
    const struct {
        double altitude_m;
        double pressure_Pa;
    } references[] = {
        {0, 101325.0}, {5000, 54019.8882}, {11000, 22632.0401},
        {15000, 12044.5528}, {20000, 5474.8774}
    };

    for (size_t i = 0; i < ARRAY_COUNT(references); i++) {
        char label[96];
        snprintf(label, sizeof(label), "altitude inversion at independent Ps %.4f Pa",
                 references[i].pressure_Pa);
        TEST_CHECK_NEAR(ctx, "AIR-REF-ALT", airdata_calc_altitude(references[i].pressure_Pa),
                        references[i].altitude_m, altitude_tolerance_m, label);
    }
}

static void test_airspeed_references(TestContext *ctx)
{
    /* Pressures and SI speeds from the reference equations, using ISA
     * density and sound speed. All reference CAS values are subsonic at
     * sea level, including the two cases with supersonic local Mach. */
    const struct {
        const char *label;
        double mach;
        double ps_Pa;
        double pt_Pa;
        double temperature_K;
        double tas_ms;
        double cas_ms;
        double eas_ms;
    } cases[] = {
        {"sea level, Mach 0.30", 0.30, 101325.0,   107853.3987, 288.150, 102.08820, 102.08820, 102.08820},
        {"10000 ft, Mach 0.60",  0.60,  69681.6416, 88879.1970, 268.338, 197.03224, 171.53952, 169.31928},
        {"30000 ft, Mach 0.85",  0.85,  30089.5625, 48258.2049, 228.714, 257.69754, 167.14426, 157.62418},
        {"40000 ft, Mach 1.40",  1.40,  18753.9029, 57185.0653, 216.650, 413.09729, 236.04349, 204.96034},
        {"60000 ft, Mach 2.00",  2.00,   7171.6277, 40451.1414, 216.650, 590.13899, 221.22803, 181.06514}
    };

    /* Centimetre-per-second resolution allows for the legacy gas constant. */
    const double speed_tolerance_ms = 0.01;
    for (size_t i = 0; i < ARRAY_COUNT(cases); i++) {
        double density = cases[i].ps_Pa / (287.05287 * cases[i].temperature_K);
        double tas = airdata_calc_tas(cases[i].mach, cases[i].temperature_K);
        TEST_CHECK_NEAR(ctx, "AIR-REF-TAS", tas, cases[i].tas_ms,
                        speed_tolerance_ms, cases[i].label);
        TEST_CHECK_NEAR(ctx, "AIR-REF-CAS", airdata_calc_cas(cases[i].pt_Pa, cases[i].ps_Pa),
                        cases[i].cas_ms, speed_tolerance_ms, cases[i].label);
        TEST_CHECK_NEAR(ctx, "AIR-REF-EAS", airdata_calc_eas(cases[i].tas_ms, density),
                        cases[i].eas_ms, speed_tolerance_ms, cases[i].label);
    }
}

static void test_flight_profiles(TestContext *ctx)
{
    SensorConfig config;
    SensorReading reading;
    AirDataState state;
    double previous_altitude = 0.0;
    double previous_true_altitude = 0.0;

    sensors_config_init(&config);
    config.mode = SENSOR_MODE_PROFILE;
    flight_profile_load_f14_cruise(&config.profile);

    for (int time_s = 0; time_s <= 1400; time_s += 50) {
        char label[96];
        snprintf(label, sizeof(label), "noiseless cruise at t=%d s", time_s);

        sensors_read(&config, time_s, &reading);
        airdata_compute(&reading, previous_altitude, time_s == 0 ? 0.0 : 50.0, &state);
        TEST_CHECK_EQUAL_INT(ctx, "AIR-CRUISE-VALID", state.valid, 1, label);
        TEST_CHECK_NEAR(ctx, "AIR-CRUISE-MACH", state.mach, reading.true_mach,
                        mach_tolerance, label);
        TEST_CHECK_NEAR(ctx, "AIR-CRUISE-ALT", state.altitude_m, reading.true_altitude_m,
                        altitude_tolerance_m, label);
        /* Two altitude samples can each differ by half a metre over 50 s. */
        double expected_vsi = (reading.true_altitude_m - previous_true_altitude) / 50.0;
        TEST_CHECK_NEAR(ctx, "AIR-CRUISE-VSI", state.vsi_ms, expected_vsi, 0.02, label);
        previous_altitude = state.altitude_m;
        previous_true_altitude = reading.true_altitude_m;
    }

    flight_profile_load_f14_intercept(&config.profile);
    for (int time_s = 0; time_s <= 1080; time_s += 10) {
        char label[96];
        snprintf(label, sizeof(label), "noiseless intercept at t=%d s", time_s);

        sensors_read(&config, time_s, &reading);
        airdata_compute(&reading, 0.0, 0.0, &state);
        TEST_CHECK_EQUAL_INT(ctx, "AIR-INT-VALID", state.valid, 1, label);
        if (!state.valid) {
            continue;
        }
        TEST_CHECK_RANGE(ctx, "AIR-INV-EAS", state.eas_ms, 0.0, state.tas_ms, label);
        TEST_CHECK_NEAR(ctx, "AIR-INV-TAS", state.tas_ms, state.mach * state.speed_of_sound_ms,
                        1e-9, label);
    }
}

static void test_invalid_readings(TestContext *ctx)
{
    const struct {
        const char *label;
        SensorReading reading;
    } cases[] = {
        {"Pt=30000 Pa below Ps=35000 Pa",
         {.total_pressure_Pa = 30000.0, .static_pressure_Pa = 35000.0, .temperature_K = 220.0}},
        {"Ps=0 Pa", {.total_pressure_Pa = 40000.0, .static_pressure_Pa = 0.0, .temperature_K = 220.0}},
        {"Ps=-1 Pa", {.total_pressure_Pa = 40000.0, .static_pressure_Pa = -1.0, .temperature_K = 220.0}},
        {"T=0 K", {.total_pressure_Pa = 40000.0, .static_pressure_Pa = 30000.0, .temperature_K = 0.0}},
        {"T=-10 K", {.total_pressure_Pa = 40000.0, .static_pressure_Pa = 30000.0, .temperature_K = -10.0}}
    };

    for (size_t i = 0; i < ARRAY_COUNT(cases); i++) {
        AirDataState state = {.valid = 1};
        airdata_compute(&cases[i].reading, 0.0, 0.0, &state);
        TEST_CHECK_EQUAL_INT(ctx, "AIR-REJECT", state.valid, 0, cases[i].label);
    }
}

int main(void)
{
    TestContext ctx;
    test_context_init(&ctx);

    test_mach_inversion(&ctx);
    test_altitude_inversion(&ctx);
    test_airspeed_references(&ctx);
    test_flight_profiles(&ctx);
    test_invalid_readings(&ctx);

    return test_summary(&ctx);
}
