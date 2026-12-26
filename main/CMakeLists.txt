idf_component_register(
    SRCS "pomodoro_main.c" "pomo_store.c"
    INCLUDE_DIRS "."
    REQUIRES kode kode_screen
)
