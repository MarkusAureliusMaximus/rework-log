cmake_minimum_required(VERSION 3.10)
project(DefectTracker C)

set(CMAKE_C_STANDARD 99)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK3 REQUIRED gtk+-3.0)
pkg_check_modules(CAIRO REQUIRED cairo)

include_directories(${GTK3_INCLUDE_DIRS} ${CAIRO_INCLUDE_DIRS})
link_directories(${GTK3_LIBRARY_DIRS} ${CAIRO_LIBRARY_DIRS})

add_definitions(${GTK3_CFLAGS_OTHER} ${CAIRO_CFLAGS_OTHER})

add_executable(DefectTracker
        main.c
        utils.h utils.c
        database.h database.c
        core.h core.c
        gui.h gui.c
        queue.h queue.c
        sqlite3.c
        utils.h
        utils.c
        database.h
        database.c
        core.h
        core.c
        gui.c
        main.c
        gui.h
        gui.h
        gui.h  # Add sqlite3.c
)

target_link_libraries(DefectTracker ${GTK3_LIBRARIES} ${CAIRO_LIBRARIES} pthread m)