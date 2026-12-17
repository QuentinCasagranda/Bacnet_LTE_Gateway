cmake_minimum_required(VERSION 3.28.0)

set(EXTRA_CONF_FILE ${CMAKE_CURRENT_SOURCE_DIR}/secrets.conf)
set(ZEPHYR_EXTRA_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/modules/gpios")

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(Gateway_bacnet)

# option to use http services
option(INCLUDE_HTML_CONTENT "Include the HTML content" ON)

FILE(GLOB_RECURSE app_sources src/*.c)

#----------
target_sources(app PRIVATE ${app_sources}) 

zephyr_ld_options(-Wl,--wrap=Device_Create_Object)
zephyr_ld_options(-Wl,--wrap=Device_Delete_Object)
#-------

# Interception des creations / suppressions d'objets (src/Fram/bacnet_object_hooks.c)
zephyr_ld_options(-Wl,--wrap=Device_Create_Object)
zephyr_ld_options(-Wl,--wrap=Device_Delete_Object)

# ---------------------- ADD  ----------------------
set(gen_dir ${ZEPHYR_BINARY_DIR}/include/generated/)

target_link_libraries(app PRIVATE zephyr_interface zephyr)

zephyr_linker_sources(SECTIONS linker/sections-rom.ld)
zephyr_linker_section(
  NAME http_resource_desc_http_service
  KVMA RAM_REGION GROUP RODATA_REGION
)


foreach(web_resource
  index.html
  main.js
)
  generate_inc_file_for_target(app
    web/${web_resource}
    ${gen_dir}/${web_resource}.gz.inc
    --gzip
  )
endforeach()

target_include_directories(app PUBLIC ./src)