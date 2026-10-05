# WHOLE_ARCHIVE keeps hal.c, whose functions only core calls.
idf_component_register(SRCS main.c hal.c REQUIRES core heap WHOLE_ARCHIVE)
