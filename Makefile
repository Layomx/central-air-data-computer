CC      = gcc
CFLAGS  = -std=c11 -Wall -Wextra -Wpedantic -O2
CFLAGS_DBG = -std=c11 -Wall -Wextra -Wpedantic -g
LDFLAGS = -lm

SRC  = src
TEST = tests
TEST_TIMEOUT ?= 10s
TEST_NAMES = test_atmosphere test_sensors test_airdata test_cadc test_logger
TEST_BINS = $(addprefix $(TEST)/,$(TEST_NAMES))

SRCS = $(SRC)/atmosphere.c \
       $(SRC)/sensors.c    \
       $(SRC)/airdata.c    \
       $(SRC)/cadc.c       \
       $(SRC)/logger.c

cadc_f14: $(SRCS) main.c
	$(CC) $(CFLAGS) -I. \
	    $(SRCS) main.c \
	    -o cadc_f14 $(LDFLAGS)
	@echo "Compilado: cadc_f14"

# Target por defecto
all: cadc_f14 $(TEST_NAMES)
	@echo ""
	@echo "Proyecto completo compilado."

run: cadc_f14
	./cadc_f14 $(ARGS)

compile_commands:
	./tools/lsp/generate-compile-commands.sh

$(TEST_NAMES): %: $(TEST)/%

$(TEST)/test_atmosphere: $(SRC)/atmosphere.c $(SRC)/atmosphere.h
$(TEST)/test_sensors: $(SRC)/atmosphere.c $(SRC)/sensors.c \
                     $(SRC)/atmosphere.h $(SRC)/sensors.h
$(TEST)/test_airdata: $(SRC)/atmosphere.c $(SRC)/sensors.c $(SRC)/airdata.c \
                     $(SRC)/atmosphere.h $(SRC)/sensors.h $(SRC)/airdata.h
$(TEST)/test_cadc $(TEST)/test_logger: $(SRCS) $(SRCS:.c=.h)

$(TEST_BINS): %: %.c $(TEST)/test_framework.c $(TEST)/test_framework.h
	$(CC) $(CFLAGS_DBG) -I$(SRC) $(filter %.c,$^) -o $@ $(LDFLAGS)
	@echo "Compilado: $(@F)"

tests: $(TEST_BINS)
	@for test in $(TEST_BINS); do \
	    printf '\nEjecutando %s\n' "$$test"; \
	    ASAN_OPTIONS="$${ASAN_OPTIONS:+$$ASAN_OPTIONS:}halt_on_error=1" \
	    UBSAN_OPTIONS="$${UBSAN_OPTIONS:+$$UBSAN_OPTIONS:}halt_on_error=1" \
	    timeout --kill-after=1s "$(TEST_TIMEOUT)" "./$$test" </dev/null || exit $$?; \
	done

clean-tests:
	rm -f $(TEST_BINS)

clean: clean-tests
	rm -f cadc_f14
	rm -f output/*.csv
	@echo "Limpieza completada"

.PHONY: all run tests compile_commands clean clean-tests $(TEST_NAMES)
