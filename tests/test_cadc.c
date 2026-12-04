/* Integration checks for the CADC state exposed to its consumers. */

#include "cadc.h"
#include "test_framework.h"

#include <stdio.h>

#define ARRAY_COUNT(array) (sizeof(array) / sizeof((array)[0]))

static void test_wing_schedule(TestContext *ctx)
{
    /* Simulator schedule from docs/physics.md. The interpolation from
     * (1.00, 50 deg) to (2.34, 68 deg) gives the last interior references. */
    const struct {
        double mach;
        double sweep_deg;
    } cases[] = {
        {0.00, 20.0}, {0.20, 20.0}, {0.40, 20.0}, {0.60, 27.5},
        {0.80, 35.0}, {0.90, 42.5}, {1.00, 50.0}, {1.50, 56.71641791},
        {2.00, 63.43283582}, {2.34, 68.0}
    };

    for (size_t i = 0; i < ARRAY_COUNT(cases); i++) {
        char label[64];
        snprintf(label, sizeof(label), "scheduled sweep at Mach %.2f", cases[i].mach);
        TEST_CHECK_NEAR(ctx, "CADC-WING-SCHEDULE", cadc_calc_wing_sweep(cases[i].mach),
                        cases[i].sweep_deg, 1e-8, label);
    }
}

static void test_constant_conditions(TestContext *ctx)
{
    const struct {
        const char *label;
        double altitude_m;
        double mach;
    } cases[] = {
        {"sea level, Mach 0.30", 0.0, 0.30},
        {"10000 ft, Mach 0.60", 3048.0, 0.60},
        {"30000 ft, Mach 0.85", 9144.0, 0.85},
        {"12000 m supersonic cruise, Mach 1.40", 12000.0, 1.40},
        {"50000 ft, Mach 2.00", 15240.0, 2.00},
        {"150 m approach, Mach 0.28", 150.0, 0.28}
    };

    for (size_t i = 0; i < ARRAY_COUNT(cases); i++) {
        CadcConfig config;
        CadcState state;
        const char *label = cases[i].label;

        cadc_config_init(&config);
        cadc_state_init(&state);
        sensors_set_constant(&config.sensor_cfg, cases[i].altitude_m, cases[i].mach);
        cadc_update(&config, 800.0, &state);

        TEST_CHECK_EQUAL_INT(ctx, "CADC-CONST-VALID", state.airdata.valid, 1, label);
        TEST_CHECK_NEAR(ctx, "CADC-CONST-MACH", state.airdata.mach, cases[i].mach, 1e-6, label);
        TEST_CHECK_NEAR(ctx, "CADC-CONST-ALT", state.airdata.altitude_m,
                        cases[i].altitude_m, 0.5, label);
        TEST_CHECK_EQUAL_INT(ctx, "CADC-CONST-SUPERSONIC", state.airdata.supersonic,
                             cases[i].mach > 1.0, label);
        TEST_CHECK_EQUAL_INT(ctx, "CADC-CONST-CYCLE", state.cycle_count, 1, label);
        TEST_CHECK_NEAR(ctx, "CADC-CONST-DT", state.dt_s, 0.0, 0.0, label);
        TEST_CHECK_NEAR(ctx, "CADC-CONST-VSI", state.airdata.vsi_ms, 0.0, 0.0, label);
        TEST_CHECK_EQUAL_INT(ctx, "CADC-CONST-ALERT", state.alerts.any_alert, 0, label);

        /* The original CAS regression returned zero. The remaining bounds
         * check the expected ordering for these particular ISA cases. */
        TEST_CHECK_RANGE(ctx, "CADC-CONST-CAS", state.airdata.cas_kt, 1.0, state.airdata.tas_kt, label);
        if (cases[i].altitude_m == 0.0) {
            /* Sea-level reference constants are rounded in the simulator. */
            TEST_CHECK_NEAR(ctx, "CADC-SEA-CAS", state.airdata.cas_kt, state.airdata.tas_kt, 0.01, label);
            TEST_CHECK_NEAR(ctx, "CADC-SEA-EAS", state.airdata.eas_kt, state.airdata.tas_kt, 0.01, label);
        } else {
            TEST_CHECK_RANGE(ctx, "CADC-CONST-EAS", state.airdata.eas_kt, 0.0, state.airdata.cas_kt, label);
        }
    }
}

typedef struct {
    int time_s;
    double altitude_m;
    double mach;
} ProfilePoint;

static void check_profile(TestContext *ctx, const CadcConfig *config, const char *name,
                          int step_s, const ProfilePoint *points, size_t count)
{
    CadcState state;
    cadc_state_init(&state);
    size_t next_point = 0;

    for (int time_s = 0; time_s <= points[count - 1].time_s; time_s += step_s) {
        char label[96];
        snprintf(label, sizeof(label), "noiseless %s at t=%d s", name, time_s);
        double previous_sweep = state.wings.sweep_deg;
        double previous_altitude = state.airdata.altitude_m;

        cadc_update(config, time_s, &state);
        TEST_CHECK_EQUAL_INT(ctx, "CADC-PROFILE-VALID", state.airdata.valid, 1, label);
        TEST_CHECK_EQUAL_INT(ctx, "CADC-PROFILE-CYCLE", state.cycle_count, time_s / step_s + 1, label);
        TEST_CHECK_NEAR(ctx, "CADC-PROFILE-TIME", state.time_s, time_s, 0.0, label);
        TEST_CHECK_NEAR(ctx, "CADC-PROFILE-DT", state.dt_s, time_s == 0 ? 0.0 : step_s, 0.0, label);

        if (state.airdata.valid) {
            TEST_CHECK_RANGE(ctx, "CADC-PROFILE-CAS", state.airdata.cas_kt, 0.0, state.airdata.tas_kt, label);
            TEST_CHECK_RANGE(ctx, "CADC-PROFILE-SWEEP", state.wings.sweep_deg, 20.0, 68.0, label);
            TEST_CHECK_NEAR(ctx, "CADC-PROFILE-AUTO", state.wings.sweep_deg,
                            cadc_calc_wing_sweep(state.airdata.mach), 1e-9, label);
            TEST_CHECK_NEAR(ctx, "CADC-PROFILE-SWEEP-RATE", state.wings.sweep_rate_dps,
                            (state.wings.sweep_deg - previous_sweep) / step_s, 1e-9, label);
            TEST_CHECK_NEAR(ctx, "CADC-PROFILE-VSI", state.airdata.vsi_ms,
                            (state.airdata.altitude_m - previous_altitude) / step_s, 1e-9, label);
        }

        if (next_point < count && time_s == points[next_point].time_s) {
            TEST_CHECK_NEAR(ctx, "CADC-PROFILE-MACH", state.airdata.mach, points[next_point].mach, 1e-6, label);
            TEST_CHECK_NEAR(ctx, "CADC-PROFILE-ALT", state.airdata.altitude_m,
                            points[next_point].altitude_m, 0.5, label);
            next_point++;
        }
    }

    TEST_CHECK_EQUAL_UINT(ctx, "CADC-PROFILE-CHECKPOINTS", (unsigned int)next_point,
                          (unsigned int)count, name);
}

static void test_flight_profiles(TestContext *ctx)
{
    const ProfilePoint cruise[] = {
        {0, 0.0, 0.0}, {500, 9500.0, 0.85}, {800, 12000.0, 1.40}, {1400, 0.0, 0.20}
    };
    const ProfilePoint intercept[] = {
        {0, 0.0, 0.0}, {90, 4000.0, 0.70}, {180, 9000.0, 1.00},
        {350, 15000.0, 2.10}, {500, 16000.0, 2.34}, {650, 14000.0, 1.80},
        {800, 8000.0, 0.90}, {1000, 1000.0, 0.35}, {1080, 0.0, 0.20}
    };
    CadcConfig config;

    cadc_config_init(&config);
    config.sensor_cfg.mode = SENSOR_MODE_PROFILE;
    flight_profile_load_f14_cruise(&config.sensor_cfg.profile);
    check_profile(ctx, &config, "cruise", 50, cruise, ARRAY_COUNT(cruise));

    flight_profile_load_f14_intercept(&config.sensor_cfg.profile);
    check_profile(ctx, &config, "intercept", 5, intercept, ARRAY_COUNT(intercept));
}

static void test_alerts_and_auto_sweep(TestContext *ctx)
{
    CadcConfig config;
    CadcState state;
    cadc_config_init(&config);
    cadc_state_init(&state);

    /* Exercise the overspeed threshold with margin from Mach inversion error. */
    sensors_set_constant(&config.sensor_cfg, 16000.0, 2.4);
    cadc_update(&config, 0.0, &state);
    TEST_CHECK_EQUAL_INT(ctx, "CADC-ALERT-MACH", state.alerts.overspeed_mach, 1, "Mach 2.4 at 16000 m");
    TEST_CHECK_EQUAL_INT(ctx, "CADC-ALERT-ANY", state.alerts.any_alert, 1, "Mach 2.4 at 16000 m");
    TEST_CHECK_EQUAL_INT(ctx, "CADC-WING-MAX", state.wings.at_max, 1, "auto sweep at Mach 2.4");
    TEST_CHECK_NEAR(ctx, "CADC-WING-SATURATION", state.wings.sweep_deg, 68.0, 0.0, "auto sweep at Mach 2.4");

    sensors_set_constant(&config.sensor_cfg, 1000.0, 0.1);
    cadc_update(&config, 10.0, &state);
    TEST_CHECK_EQUAL_INT(ctx, "CADC-ALERT-LOW-SPEED", state.alerts.low_speed, 1, "Mach 0.1 at 1000 m");
    TEST_CHECK_EQUAL_INT(ctx, "CADC-ALERT-MACH", state.alerts.overspeed_mach, 0, "Mach alert clears at Mach 0.1");
    TEST_CHECK_EQUAL_INT(ctx, "CADC-ALERT-ANY", state.alerts.any_alert, 1, "Mach 0.1 at 1000 m");
    TEST_CHECK_EQUAL_INT(ctx, "CADC-WING-MIN", state.wings.at_min, 1, "auto sweep at Mach 0.1");
    TEST_CHECK_NEAR(ctx, "CADC-WING-SATURATION", state.wings.sweep_deg, 20.0, 0.0, "auto sweep at Mach 0.1");
    TEST_CHECK_NEAR(ctx, "CADC-WING-RATE", state.wings.sweep_rate_dps, -4.8, 1e-9,
                    "auto sweep from 68 to 20 degrees over 10 s");
}

int main(void)
{
    TestContext ctx;
    test_context_init(&ctx);

    test_wing_schedule(&ctx);
    test_constant_conditions(&ctx);
    test_flight_profiles(&ctx);
    test_alerts_and_auto_sweep(&ctx);

    return test_summary(&ctx);
}
