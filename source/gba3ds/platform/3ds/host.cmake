# Nintendo 3DS executable and CIA (included by the project's CMakeLists.txt).
if(TARGET mf_game)
    set(G3 mf)
    set(G3_NAME "Metroid Fusion")
    set(G3_FOLDER "MetroidFusion")
    set(G3_ID 0xF8CA1)
    set(G3_PRODUCT "CTR-P-MFUS")
    set(G3_DEFS G3_PANEL_COLOR=0x2A1850 G3_WARP_ENV="MF_WARP" G3_SAVE="MetroidFusion.sav")
    set(G3_LIBS mf_port mf_game mf_data mf_port)
else()
    set(G3 mzm)
    set(G3_NAME "Metroid Zero Mission")
    set(G3_FOLDER "MetroidZeroMission")
    set(G3_ID 0xF8CA0)
    set(G3_PRODUCT "CTR-P-MZMU")
    set(G3_DEFS G3_PANEL_COLOR=0x3C1C14 G3_HAS_SUPER_AMMO G3_WARP_ENV="MZM_WARP" G3_SAVE="MetroidZeroMission.sav")
    set(G3_LIBS mzm_port mzm_game mzm_port)
endif()
file(STRINGS platform/3ds/version.txt G3_VERSION LIMIT_COUNT 1)

# Enums are ints, like in the GBA and PC builds (the ARM default is the
# smallest type, which would change the game's structs).
foreach(t mf_game mf_data mf_port mzm_game mzm_port)
    if(TARGET ${t})
        target_compile_options(${t} PRIVATE -O2 -fno-short-enums)
    endif()
endforeach()
# GCC 14+ makes some of the decompilation's old C habits errors.
foreach(t mf_game mf_data mzm_game)
    if(TARGET ${t})
        target_compile_options(${t} PRIVATE -fpermissive -Werror=implicit-function-declaration)
    endif()
endforeach()
target_compile_options(${G3}_port PRIVATE -O3)

# Names and goals for the touch screen, built like the game's own files.
target_sources(${G3}_game PRIVATE ${CMAKE_SOURCE_DIR}/platform/3ds/game_${G3}.c)
set_source_files_properties(${CMAKE_SOURCE_DIR}/platform/3ds/game_${G3}.c PROPERTIES
    INCLUDE_DIRECTORIES ${CMAKE_SOURCE_DIR}/platform/3ds)

add_executable(${G3}_3ds platform/3ds/host_3ds.c)
target_compile_options(${G3}_3ds PRIVATE -std=gnu11 -O2 -Wall -Wextra)
target_compile_definitions(${G3}_3ds PRIVATE G3_DIR="${G3_FOLDER}" G3_TITLE="${G3_NAME} v${G3_VERSION}" ${G3_DEFS})
target_link_libraries(${G3}_3ds PRIVATE ${G3_LIBS} citro2d citro3d ctru m)
target_link_options(${G3}_3ds PRIVATE -Wl,--no-enum-size-warning -Wl,-Map,${CMAKE_BINARY_DIR}/${G3}.map)

find_program(MAKEROM makerom REQUIRED NO_CMAKE_FIND_ROOT_PATH)
find_program(BANNERTOOL bannertool REQUIRED NO_CMAKE_FIND_ROOT_PATH)
set(M ${CMAKE_SOURCE_DIR}/platform/3ds)
set(OUT ${CMAKE_BINARY_DIR}/${G3_FOLDER}-3DS-v${G3_VERSION})
add_custom_command(TARGET ${G3}_3ds POST_BUILD
    COMMAND ${BANNERTOOL} makesmdh -s "${G3_NAME}" -l "${G3_NAME} v${G3_VERSION}" -p "Native 3DS port"
            -i ${M}/${G3}-icon.png -f visible,nosavebackups -o ${G3}.icn
    COMMAND ${BANNERTOOL} makebanner -i ${M}/${G3}-banner.png -a ${M}/banner.wav -o ${G3}.bnr
    COMMAND ${MAKEROM} -f cia -o ${OUT}.cia -rsf ${M}/game.rsf -target t -exefslogo -elf $<TARGET_FILE:${G3}_3ds>
            -icon ${G3}.icn -banner ${G3}.bnr "-DAPP_TITLE=${G3_NAME}" -DAPP_ID=${G3_ID} -DAPP_PRODUCT=${G3_PRODUCT}
    COMMAND ${CTR_3DSXTOOL_EXE} $<TARGET_FILE:${G3}_3ds> ${OUT}.3dsx --smdh=${G3}.icn
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR} VERBATIM)
