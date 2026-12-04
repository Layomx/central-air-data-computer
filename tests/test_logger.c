#define _POSIX_C_SOURCE 200809L

#include "logger.h"
#include "test_framework.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ARRAY_COUNT(array) (sizeof(array) / sizeof((array)[0]))

static void test_validation(TestContext *ctx)
{
    const struct {
        const char *label;
        double mach;
        double altitude_m;
        double tas_kt;
        double cas_kt;
        double temperature_K;
        double density_ratio;
        double pressure_Pa;
        int valid;
        ValidationResult result;
        const char *detail;
    } cases[] = {
        {"cruise at Mach 0.85", 0.85, 9144, 500, 320, 229, 0.37, 17000, 1, VALIDATION_OK, NULL},
        {"cruise at Mach 1.40", 1.40, 11887, 803, 465, 217, 0.25, 39000, 1, VALIDATION_OK, NULL},
        {"ground at Mach 0", 0.0, 0, 0, 0, 288, 1.0, 0, 1, VALIDATION_OK, NULL},
        {"Mach=-0.10", -0.10, 5000, 300, 200, 255, 0.60, 10000, 1, VALIDATION_INVALID,
         "Mach negativo"},
        {"CAS=500 kt exceeds TAS=400 kt", 0.85, 9144, 400, 500, 229, 0.37, 17000, 1,
         VALIDATION_INVALID, "CAS > TAS"},
        {"temperature=150 K", 1.00, 11000, 590, 390, 150, 0.36, 27000, 1, VALIDATION_WARN,
         "Temperatura < 180K"},
        {"pressure field=-100 Pa", 0.50, 5000, 320, 280, 255, 0.60, -100, 1,
         VALIDATION_INVALID, "Presion dinamica negativa"},
        {"airdata valid=0", 0.0, 0, 0, 0, 0, 0.0, 0, 0, VALIDATION_INVALID,
         "airdata marcado como invalido por el CADC"}
    };

    for (size_t i = 0; i < ARRAY_COUNT(cases); i++) {
        const CadcState state = {
            .airdata = {
                .mach = cases[i].mach,
                .altitude_m = cases[i].altitude_m,
                .tas_kt = cases[i].tas_kt,
                .cas_kt = cases[i].cas_kt,
                .eas_kt = cases[i].cas_kt * 0.9,
                .static_temp_K = cases[i].temperature_K,
                .density_ratio = cases[i].density_ratio,
                .dynamic_pressure_Pa = cases[i].pressure_Pa,
                .valid = cases[i].valid
            }
        };
        ValidationReport report;
        logger_validate(&state, &report);
        TEST_CHECK_EQUAL_INT(ctx, "LOG-VAL-RESULT", report.result, cases[i].result, cases[i].label);

        const char *actual = report.first_fault_desc;
        const char *expected = cases[i].detail;
        char label[224];
        snprintf(label, sizeof(label), "%s: first diagnostic received \"%s\", expected \"%s\"",
                 cases[i].label, actual ? actual : "(none)", expected ? expected : "(none)");
        TEST_CHECK(ctx, "LOG-VAL-DIAGNOSTIC", actual == expected ||
                   (actual && expected && strcmp(actual, expected) == 0), label);
    }
}

static void test_pitot_fault_detection(TestContext *ctx)
{
    LoggerState logger;
    int result = logger_init(&logger, NULL, LOG_WARN);
    TEST_CHECK_EQUAL_INT(ctx, "LOG-FAULT-INIT", result, 0, "initialize diagnostics without CSV");
    if (result != 0) {
        return;
    }

    SensorReading reading = {
        .total_pressure_Pa = 45000.0,
        .static_pressure_Pa = 30000.0,
        .temperature_K = 229.0
    };
    for (int cycle = 1; cycle <= 5; cycle++) {
        char label[64];
        snprintf(label, sizeof(label), "healthy cycle %d, Pt=45000 Pa", cycle);
        logger_update_fault_detection(&logger, &reading);
        TEST_CHECK_EQUAL_INT(ctx, "LOG-FAULT-COUNT", logger.faults.pitot_fault_cycles, 0, label);
        TEST_CHECK_EQUAL_INT(ctx, "LOG-FAULT-PITOT", logger.faults.pitot_failed, 0, label);
        TEST_CHECK_EQUAL_INT(ctx, "LOG-FAULT-ANY", logger.faults.any_failed, 0, label);
    }

    reading.total_pressure_Pa = 0.0;
    for (int cycle = 1; cycle <= 15; cycle++) {
        char label[64];
        snprintf(label, sizeof(label), "consecutive bad cycle %d, Pt=0 Pa", cycle);
        logger_update_fault_detection(&logger, &reading);
        int failed = cycle >= LOGGER_FAULT_THRESHOLD;
        TEST_CHECK_EQUAL_INT(ctx, "LOG-FAULT-COUNT", logger.faults.pitot_fault_cycles, cycle, label);
        TEST_CHECK_EQUAL_INT(ctx, "LOG-FAULT-PITOT", logger.faults.pitot_failed, failed, label);
        TEST_CHECK_EQUAL_INT(ctx, "LOG-FAULT-ANY", logger.faults.any_failed, failed, label);
        TEST_CHECK_EQUAL_INT(ctx, "LOG-FAULT-STATIC", logger.faults.static_failed, 0, label);
        TEST_CHECK_EQUAL_INT(ctx, "LOG-FAULT-TEMP", logger.faults.temp_failed, 0, label);
    }
    logger_close(&logger);
}

static void check_csv(TestContext *ctx, const char *path, int expected_rows)
{
    static const char expected_header[] =
        "time_s,mach,supersonic,altitude_ft,altitude_m,tas_kt,cas_kt,eas_kt,"
        "vsi_ftmin,static_temp_K,static_temp_C,density_ratio,dynamic_pressure_Pa,"
        "speed_of_sound_ms,sweep_deg,sweep_rate_dps,wing_auto,alert_any,alert_mach,"
        "alert_cas,alert_alt,alert_sensor,alert_low_speed,pt_Pa,ps_Pa,sensor_temp_K,"
        "airdata_valid,cycle\n";

    FILE *csv = fopen(path, "r");
    TEST_CHECK(ctx, "LOG-CSV-REOPEN", csv != NULL, path);
    if (!csv) {
        return;
    }

    char line[1024] = "";
    int header_ok = fgets(line, sizeof(line), csv) && strcmp(line, expected_header) == 0;
    TEST_CHECK(ctx, "LOG-CSV-HEADER", header_ok, path);
    if (!header_ok) {
        fprintf(stderr, "  CSV header received \"%s\"; expected \"%s\"\n", line, expected_header);
    }

    int rows = 0;
    while (fgets(line, sizeof(line), csv)) {
        /* Count nonempty records and reject an empty or truncated record. */
        if (line[0] == '\n' || !strchr(line, '\n')) {
            fprintf(stderr, "  incomplete or empty CSV record at data row %d\n", rows + 1);
            TEST_CHECK(ctx, "LOG-CSV-RECORD", 0, path);
            break;
        }
        rows++;
    }
    TEST_CHECK_EQUAL_INT(ctx, "LOG-CSV-READ", ferror(csv), 0, path);
    TEST_CHECK_EQUAL_INT(ctx, "LOG-CSV-ROWS", rows, expected_rows, path);
    TEST_CHECK_EQUAL_INT(ctx, "LOG-CSV-READ-CLOSE", fclose(csv), 0, path);
}

static void test_csv_flight(TestContext *ctx, const char *path, const CadcConfig *config,
                            int cycles, double step_s)
{
    CadcState state;
    LoggerState logger;
    cadc_state_init(&state);

    int result = logger_init(&logger, path, LOG_ERROR);
    TEST_CHECK_EQUAL_INT(ctx, "LOG-CSV-INIT", result, 0, path);
    TEST_CHECK_EQUAL_INT(ctx, "LOG-CSV-OPEN", logger.csv_open, 1, path);
    TEST_CHECK(ctx, "LOG-CSV-STREAM", logger.csv_file != NULL, path);
    if (result != 0) {
        return;
    }

    int invalid = 0;
    int supersonic = 0;
    int alerts = 0;
    for (int cycle = 0; cycle < cycles; cycle++) {
        cadc_update(config, cycle * step_s, &state);
        logger_log_cycle(&logger, &state);
        invalid += !state.airdata.valid;
        supersonic += state.airdata.valid && state.airdata.supersonic;
        alerts += state.alerts.any_alert != 0;
    }

    TEST_CHECK_EQUAL_INT(ctx, "LOG-STATS-CYCLES", logger.total_cycles, cycles, path);
    TEST_CHECK_EQUAL_INT(ctx, "LOG-STATS-INVALID", logger.invalid_cycles, invalid, path);
    TEST_CHECK_EQUAL_INT(ctx, "LOG-STATS-SUPERSONIC", logger.supersonic_cycles, supersonic, path);
    TEST_CHECK_EQUAL_INT(ctx, "LOG-STATS-ALERTS", logger.alert_cycles, alerts, path);
    TEST_CHECK_EQUAL_INT(ctx, "LOG-CSV-COUNT", logger.csv_rows_written, cycles, path);

    logger_close(&logger);
    TEST_CHECK_EQUAL_INT(ctx, "LOG-CSV-WRITE-CLOSE", logger.csv_open, 0, path);
    TEST_CHECK(ctx, "LOG-CSV-STREAM-CLOSE", logger.csv_file == NULL, path);
    check_csv(ctx, path, cycles);
    TEST_CHECK_EQUAL_INT(ctx, "LOG-CSV-REMOVE", remove(path), 0, path);
}

static void test_csv(TestContext *ctx)
{
    const char *tmpdir = getenv("TMPDIR");
    if (!tmpdir || !*tmpdir) {
        tmpdir = "/tmp";
    }

    char directory[PATH_MAX];
    int length = snprintf(directory, sizeof(directory), "%s/cadc-logger.XXXXXX", tmpdir);
    TEST_CHECK_RANGE(ctx, "LOG-CSV-DIR-PATH", length, 0, sizeof(directory) - 1, "temporary directory path length");
    if (length < 0 || (size_t)length >= sizeof(directory)) {
        return;
    }

    char *created = mkdtemp(directory);
    TEST_CHECK(ctx, "LOG-CSV-DIR-CREATE", created != NULL, directory);
    if (!created) {
        return;
    }

    char path[sizeof(directory) + sizeof("/intercept.csv")];
    CadcConfig config;
    cadc_config_init(&config);
    config.sensor_cfg.mode = SENSOR_MODE_PROFILE;

    flight_profile_load_f14_cruise(&config.sensor_cfg.profile);
    snprintf(path, sizeof(path), "%s/cruise.csv", directory);
    test_csv_flight(ctx, path, &config, 1401, 1.0);

    flight_profile_load_f14_intercept(&config.sensor_cfg.profile);
    snprintf(path, sizeof(path), "%s/intercept.csv", directory);
    test_csv_flight(ctx, path, &config, 5401, 0.2);

    sensors_enable_noise(&config.sensor_cfg, 99);
    snprintf(path, sizeof(path), "%s/noisy.csv", directory);
    test_csv_flight(ctx, path, &config, 2161, 0.5);

    TEST_CHECK_EQUAL_INT(ctx, "LOG-CSV-DIR-REMOVE", rmdir(directory), 0, directory);
}

int main(void)
{
    TestContext ctx;
    test_context_init(&ctx);

    test_validation(&ctx);
    test_pitot_fault_detection(&ctx);
    test_csv(&ctx);

    return test_summary(&ctx);
}
