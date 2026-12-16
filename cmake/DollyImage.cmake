# Reuse the host libraries in the full build. The standalone build compiles
# only the shared image format and file backend into the same executable.
add_executable(dolly-image
  "${PROJECT_SOURCE_DIR}/src/dolly_image_tool.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_apple_media.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_mac_system.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_hfs_plus_catalog.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_hfs_standard_layout.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_hfs_standard_writer.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_sha256.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_allocation_probe.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_vet_audit_engine.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_sfs_shrink_proof.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_ffs_relocate.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_vet_ffs_engine.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_unformat_snapshot.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_ffs_analyze.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_dly_writer.c")
target_include_directories(dolly-image PRIVATE "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(dolly-image PRIVATE dollydosargs)
if(TARGET dollyhfsaudit)
  target_link_libraries(dolly-image PRIVATE dollyhfsaudit)
else()
  target_sources(dolly-image PRIVATE "${PROJECT_SOURCE_DIR}/src/dolly_hfs_audit.c"
    "${PROJECT_SOURCE_DIR}/src/dolly_hfs_resize.c"
    "${PROJECT_SOURCE_DIR}/src/dolly_hfs_repair.c"
    "${PROJECT_SOURCE_DIR}/src/dolly_hfs_plus.c"
    "${PROJECT_SOURCE_DIR}/src/dolly_relocation.c"
    "${PROJECT_SOURCE_DIR}/src/dolly_relocation_view.c")
endif()
if(TARGET dollydlyreader)
  target_link_libraries(dolly-image PRIVATE dollydlyreader dollychecksum)
else()
  target_sources(dolly-image PRIVATE
    "${PROJECT_SOURCE_DIR}/src/dolly_block_source.c"
    "${PROJECT_SOURCE_DIR}/src/dolly_file_source.c"
    "${PROJECT_SOURCE_DIR}/src/dolly_checksum.c"
    "${PROJECT_SOURCE_DIR}/src/dolly_dly_codec.c"
    "${PROJECT_SOURCE_DIR}/src/dolly_dly_reader.c")
endif()
if(WIN32)
  target_link_libraries(dolly-image PRIVATE bcrypt)
endif()
if(MSVC)
  target_compile_definitions(dolly-image PRIVATE _CRT_SECURE_NO_WARNINGS)
elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dolly-image PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

add_executable(test-hfs-standard-layout
  "${PROJECT_SOURCE_DIR}/tests/test_hfs_standard_layout.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_hfs_standard_layout.c")
target_include_directories(test-hfs-standard-layout PRIVATE "${PROJECT_SOURCE_DIR}/include")
if(MSVC)
  target_compile_options(test-hfs-standard-layout PRIVATE /UNDEBUG)
elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-hfs-standard-layout PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME hfs_standard_target_geometry COMMAND test-hfs-standard-layout)

add_executable(test-snapshot-exact-copy
  "${PROJECT_SOURCE_DIR}/tests/test_snapshot_exact_copy.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_unformat_snapshot.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_vet_ffs_engine.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_sha256.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_block_source.c"
  "${PROJECT_SOURCE_DIR}/src/dolly_file_source.c")
target_include_directories(test-snapshot-exact-copy PRIVATE "${PROJECT_SOURCE_DIR}/include")
if(MSVC)
  target_compile_options(test-snapshot-exact-copy PRIVATE /UNDEBUG)
elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-snapshot-exact-copy PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
endif()

install(TARGETS dolly-image RUNTIME DESTINATION bin)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  set(hfs_plugin_dispatch_test)
  if(TARGET test-hfs-shapeshifter)
    set(hfs_plugin_dispatch_test $<TARGET_FILE:test-hfs-shapeshifter>)
  endif()
  add_test(NAME image_tool_hfs_standard_audit
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/test_hfs_audit.py"
      $<TARGET_FILE:dolly-image> ${hfs_plugin_dispatch_test})
  add_test(NAME image_tool_mac_system_preflight
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/test_mac_system.py"
      $<TARGET_FILE:dolly-image>)
  add_test(NAME image_tool_hfs_plus_catalog_preflight
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/test_hfs_plus_catalog.py"
      $<TARGET_FILE:dolly-image> ${hfs_plugin_dispatch_test})
  add_test(NAME hfs_classic_name_filedisk_qa
    COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/test_hfs_classic_name_qa.py")
  add_test(NAME hfs_classic_thread_filedisk_qa
    COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/test_hfs_classic_thread_qa.py"
      $<TARGET_FILE:dolly-image> ${hfs_plugin_dispatch_test})
  add_test(NAME image_tool_unformat_snapshot
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/test_unformat_snapshot.py"
      $<TARGET_FILE:dolly-image> $<TARGET_FILE:test-snapshot-exact-copy>)
  add_test(NAME image_tool_round_trip
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/test_image_tool.py"
      $<TARGET_FILE:dolly-image>)
  add_test(NAME image_tool_amigados_round_trip
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/test_image_tool.py"
      $<TARGET_FILE:dolly-image> AMIGADOS)
endif()
