cmake_minimum_required(VERSION 3.13)
project(dolly C)
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Native 68000 smoke-only mode: NO POSIX backend, NO disk access.
# Cross-build with the separate AmigaOS toolchain file and an installed SDK.
option(DOLLY_NATIVE_ONLY "Build only native AmigaOS smoke executable" OFF)
option(DOLLY_NATIVE_M68000 "Pass -m68000 for classic Motorola 68000" OFF)
# Optional NDK compile target for the AmigaDOS preferences notification adapter.
# This does not yet create a working GadTools event loop or plugin loader.
option(DOLLY_NATIVE_GUI_WATCH "Compile AmigaDOS screen/font notify adapter (NDK required)" OFF)
option(DOLLY_IMAGE_ONLY "Build only the desktop image command-line tool" OFF)
option(DOLLY_QA_SHAPESHIFTER_RESIZE "Include qualified native ShapeShifter HFS resize, conversion and repair" ON)
add_library(dollydosargs STATIC src/dolly_dos_args.c)
target_include_directories(dollydosargs PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollydosargs PRIVATE -Wall -Wextra -Wpedantic -Werror)
  if(DOLLY_NATIVE_M68000)
    target_compile_options(dollydosargs PRIVATE -m68000)
  endif()
endif()
if(DOLLY_IMAGE_ONLY)
  if(DOLLY_NATIVE_ONLY OR DOLLY_NATIVE_M68000)
    message(FATAL_ERROR "DOLLY_IMAGE_ONLY requires a desktop toolchain")
  endif()
  enable_testing()
  include(cmake/DollyImage.cmake)
  return()
endif()

# Portable operation state is independent of every GUI and disk adapter.
# Both host and Amiga cross-builds compile the same C99 implementation.
enable_testing()
add_library(dollyoperation STATIC src/dolly_operation_session.c)
target_include_directories(dollyoperation PUBLIC ${PROJECT_SOURCE_DIR}/include)
add_executable(test-operation-session tests/test_operation_session.c)
target_link_libraries(test-operation-session PRIVATE dollyoperation)
add_test(NAME operation_session_hide_does_not_cancel COMMAND test-operation-session)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyoperation PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_compile_options(test-operation-session PRIVATE -UNDEBUG)
  if(DOLLY_NATIVE_M68000)
    target_compile_options(dollyoperation PRIVATE -m68000)
    target_compile_options(test-operation-session PRIVATE -m68000)
    target_link_options(test-operation-session PRIVATE -m68000)
  endif()
endif()

# Bounded write/flush/readback policy, independent of the target transport.
add_library(dollyblocktarget STATIC src/dolly_block_target.c)
target_include_directories(dollyblocktarget PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyblocktarget PRIVATE -Wall -Wextra -Wpedantic -Werror)
  if(DOLLY_NATIVE_M68000)
    target_compile_options(dollyblocktarget PRIVATE -m68000)
  endif()
endif()

add_library(dollyrestoresource STATIC src/dolly_restore_source.c src/dolly_restore_transfer.c src/dolly_apple_media.c src/dolly_mac_system.c)
target_include_directories(dollyrestoresource PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyrestoresource PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
if(DOLLY_NATIVE_M68000)
  target_compile_options(dollyrestoresource PRIVATE -m68000)
endif()

# Shared relocation planner and read-only projection.
add_library(dollyrelocation STATIC src/dolly_relocation.c src/dolly_relocation_view.c)
target_include_directories(dollyrelocation PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyrelocation PRIVATE -Wall -Wextra -Wpedantic -Werror)
  if(DOLLY_NATIVE_M68000)
    target_compile_options(dollyrelocation PRIVATE -m68000)
  endif()
endif()

# Read-only Classic HFS metadata checks. Kept out of the native executable
# until a native caller is added; compile the same code for the MC68000.
add_library(dollyhfsaudit STATIC src/dolly_hfs_audit.c src/dolly_hfs_resize.c src/dolly_hfs_repair.c src/dolly_hfs_plus.c)
target_include_directories(dollyhfsaudit PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dollyhfsaudit PUBLIC dollyrestoresource dollyrelocation)
add_library(dollyhfsthread STATIC src/dolly_hfs_thread_journal.c)
target_include_directories(dollyhfsthread PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dollyhfsthread PUBLIC dollyhfsaudit dollysha256)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyhfsthread PRIVATE -Wall -Wextra -Wpedantic -Werror)
  if(DOLLY_NATIVE_M68000)
    target_compile_options(dollyhfsthread PRIVATE -m68000)
  endif()
endif()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyhfsaudit PRIVATE -Wall -Wextra -Wpedantic -Werror)
  if(DOLLY_NATIVE_M68000)
    target_compile_options(dollyhfsaudit PRIVATE -m68000)
  endif()
endif()

add_library(dollyshape STATIC src/dolly_shapeshifter_resize.c)
target_link_libraries(dollyshape PUBLIC dollyhfsaudit dollyrestoresource)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyshape PRIVATE -Wall -Wextra -Wpedantic -Werror)
  if(DOLLY_NATIVE_M68000)
    target_compile_options(dollyshape PRIVATE -m68000)
  endif()
endif()

# Shared content-based minimum size preflight (pure C99; host + m68k).
add_library(dollyguimin STATIC src/dolly_gui_minimum.c)
target_include_directories(dollyguimin PUBLIC ${PROJECT_SOURCE_DIR}/include)
add_executable(test-gui-minimum tests/test_gui_minimum.c)
target_link_libraries(test-gui-minimum PRIVATE dollyguimin)
add_test(NAME gui_content_minimum COMMAND test-gui-minimum)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyguimin PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_compile_options(test-gui-minimum PRIVATE -UNDEBUG)
  if(DOLLY_NATIVE_M68000)
    target_compile_options(dollyguimin PRIVATE -m68000)
    target_compile_options(test-gui-minimum PRIVATE -m68000)
    target_link_options(test-gui-minimum PRIVATE -m68000)
  endif()
endif()

# Endpoint roles, whole-unit/partition/file selections and safe target gating.
add_library(dollyendpoint STATIC src/dolly_endpoint.c)
target_include_directories(dollyendpoint PUBLIC ${PROJECT_SOURCE_DIR}/include)
add_executable(test-endpoint tests/test_endpoint.c src/dolly_plugin_catalog.c)
target_link_libraries(test-endpoint PRIVATE dollyendpoint)
add_test(NAME endpoint_selection_safety COMMAND test-endpoint)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyendpoint PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_compile_options(test-endpoint PRIVATE -UNDEBUG)
  if(DOLLY_NATIVE_M68000)
    target_compile_options(dollyendpoint PRIVATE -m68000)
    target_compile_options(test-endpoint PRIVATE -m68000)
    target_link_options(test-endpoint PRIVATE -m68000)
  endif()
endif()

# Diagnostics and their portable tests shared by host and native builds.
# M0: classic AmigaDOS DOLLY: resource path conventions, OS-independent.
add_library(dollypaths STATIC src/dolly_paths.c)
target_include_directories(dollypaths PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollypaths PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-paths tests/test_paths.c)
target_link_libraries(test-paths PRIVATE dollypaths)
add_test(NAME dolly_assign_resource_paths COMMAND test-paths)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-paths PRIVATE -UNDEBUG)
endif()

# Optional files may disable only their dependent features.
# Device database entries are untrusted suggestions, NEVER DMA authorization.
add_library(dollyresources STATIC src/dolly_resources.c)
target_include_directories(dollyresources PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dollyresources PUBLIC dollypaths)
add_library(dollydeviceprofiles STATIC src/dolly_device_profiles.c)
target_include_directories(dollydeviceprofiles PUBLIC ${PROJECT_SOURCE_DIR}/include)
add_executable(test-resources tests/test_resources.c)
target_link_libraries(test-resources PRIVATE dollyresources)
add_test(NAME optional_resources_graceful_degradation COMMAND test-resources)
add_executable(test-device-profiles tests/test_device_profiles.c)
target_link_libraries(test-device-profiles PRIVATE dollydeviceprofiles)
add_test(NAME device_profile_suggestions_only COMMAND test-device-profiles)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyresources PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_compile_options(dollydeviceprofiles PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_compile_options(test-resources PRIVATE -UNDEBUG)
  target_compile_options(test-device-profiles PRIVATE -UNDEBUG)
endif()

# M0 integrity is exact release/version plus a streaming CRC32 checksum.
add_library(dollychecksum STATIC src/dolly_checksum.c)
target_include_directories(dollychecksum PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollychecksum PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-checksum tests/test_checksum.c)
target_link_libraries(test-checksum PRIVATE dollychecksum)
add_test(NAME crc32_integrity_stream COMMAND test-checksum)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-checksum PRIVATE -UNDEBUG)
endif()
# The database may suggest a conservative Dolly-local transfer limit,
# never alter system configuration or authorize physical DMA access.
add_library(dollyprofileconfig STATIC src/dolly_profile_config.c)
target_include_directories(dollyprofileconfig PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dollyprofileconfig PUBLIC dollydeviceprofiles)
add_executable(test-profile-config tests/test_profile_config.c)
target_link_libraries(test-profile-config PRIVATE dollyprofileconfig)
add_test(NAME device_local_config_proposals COMMAND test-profile-config)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyprofileconfig PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_compile_options(test-profile-config PRIVATE -UNDEBUG)
endif()

# In-process executable self-check runs inside Dolly, not a separate launcher.
add_library(dollyselfcheck STATIC
  src/dolly_selfcheck_embedded.c src/dolly_version.c)
target_include_directories(dollyselfcheck PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dollyselfcheck PUBLIC dollychecksum)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyselfcheck PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-selfcheck tests/test_selfcheck_embedded.c)
target_link_libraries(test-selfcheck PRIVATE dollyselfcheck)
add_test(NAME self_executable_crc32_check COMMAND test-selfcheck)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-selfcheck PRIVATE -UNDEBUG)
endif()

# M0 read-only comparison of RDB-declared geometry against actual media
# or MBR 0x76 container size, obtained independently by the caller.
add_library(dollycapacity STATIC src/dolly_capacity_audit.c)
target_include_directories(dollycapacity PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollycapacity PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-capacity-audit tests/test_capacity_audit.c)
target_link_libraries(test-capacity-audit PRIVATE dollycapacity)
add_test(NAME rdb_media_capacity_audit COMMAND test-capacity-audit)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-capacity-audit PRIVATE -UNDEBUG)
endif()

add_library(dollydmadiagnostics STATIC src/dolly_dma_diagnostics.c)
target_include_directories(dollydmadiagnostics PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dollydmadiagnostics PUBLIC dollydeviceprofiles)
if(DOLLY_NATIVE_M68000)
  foreach(target dollypaths dollychecksum dollyselfcheck)
    target_compile_options(${target} PRIVATE -m68000)
  endforeach()
endif()

if(DOLLY_NATIVE_ONLY)
  add_executable(dolly-native-smoke
    amiga/dolly_native_smoke.c
    src/dolly_block_source.c src/dolly_rdb.c src/dolly_rdb_audit.c
    src/dolly_inventory.c src/dolly_io_plan.c src/dolly_maxtransfer.c
    src/dolly_dma_policy.c src/dolly_dma_advice.c)
  target_link_libraries(dolly-native-smoke PRIVATE dollydosargs dollypaths dollyselfcheck)
  target_include_directories(dolly-native-smoke PRIVATE
    ${PROJECT_SOURCE_DIR}/include)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(dolly-native-smoke PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
    if(DOLLY_NATIVE_M68000)
      target_compile_options(dolly-native-smoke PRIVATE -m68000)
      target_link_options(dolly-native-smoke PRIVATE -m68000)
      target_compile_definitions(dolly-native-smoke PRIVATE DOLLY_AMIGAOS_MEMORY_PROFILING)
    endif()
  endif()
  # Real Intuition screen smoke, AmigaOS 2.x+ only. No device I/O.
  if(DOLLY_NATIVE_M68000)
    add_library(dollyamigawrite STATIC amiga/dolly_amiga_write.c amiga/dolly_amiga_retry_settings.c src/dolly_dma_policy.c)
    target_include_directories(dollyamigawrite PUBLIC ${PROJECT_SOURCE_DIR}/amiga)
    target_compile_options(dollyamigawrite PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror)
    target_link_libraries(dollyamigawrite PUBLIC dollyblocktarget)
    # Private read-only verification of the same offline-disk entry point as Disk Vet.
    add_executable(dolly-vet-driver-qa EXCLUDE_FROM_ALL amiga/dolly_vet_driver_qa.c
      amiga/dolly_amiga_partition_scan.c amiga/dolly_amiga_physical_catalog.c
      amiga/dolly_amiga_source.c src/dolly_block_source.c src/dolly_io_plan.c src/dolly_rdb.c)
    target_compile_options(dolly-vet-driver-qa PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror
      -ffunction-sections -fdata-sections)
    target_link_options(dolly-vet-driver-qa PRIVATE -m68000 -Wl,--gc-sections)
    target_link_libraries(dolly-vet-driver-qa PRIVATE dollyamigawrite amiga)
    # Private controller baseline, never a production probe or writer.
    add_executable(dolly-a4091-read-qa EXCLUDE_FROM_ALL amiga/dolly_a4091_read_qa.c)
    target_compile_options(dolly-a4091-read-qa PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-a4091-read-qa PRIVATE -m68000)
    # Private WinUAE QA only. The target has a memory backend and is not packaged.
    set(dolly_unformat_qa_sources
      amiga/dolly_unformat_guard_qa.c amiga/dolly_amiga_physical_catalog.c
      src/dolly_maintenance_lease.c src/dolly_block_source.c src/dolly_rdb.c src/dolly_disk_vet.c
      src/dolly_unformat_reference_txn.c src/dolly_unformat_resume_iff.c src/dolly_sha256.c
      src/dolly_unformat_selective_txn.c src/dolly_unformat_ffs_selective.c
      src/dolly_unformat_pfs.c src/dolly_unformat_pfs_patch.c src/dolly_unformat_sfs.c
      src/dolly_unformat_ffs.c src/dolly_vet_ffs_engine.c src/dolly_allocation_probe.c
      src/dolly_vet_audit_host.c src/dolly_vet_audit_engine.c)
    enable_language(ASM)
    add_executable(dolly-unformat-guard-qa EXCLUDE_FROM_ALL ${dolly_unformat_qa_sources}
      amiga/dolly_maintenance_endpoint_qa.c)
    add_executable(dolly-unformat-exec-qa EXCLUDE_FROM_ALL ${dolly_unformat_qa_sources}
      amiga/dolly_maintenance_exec_qa.c amiga/dolly_maintenance_exec_vectors_qa.S)
    target_compile_definitions(dolly-unformat-guard-qa PRIVATE DOLLY_QA_TRANSACTION_ENDPOINT)
    target_compile_definitions(dolly-unformat-exec-qa PRIVATE DOLLY_QA_EXEC_TRANSACTION)
    add_executable(dolly-unformat-mounted-qa EXCLUDE_FROM_ALL ${dolly_unformat_qa_sources}
      amiga/dolly_maintenance_exec_qa.c amiga/dolly_maintenance_exec_vectors_qa.S)
    target_compile_definitions(dolly-unformat-mounted-qa PRIVATE DOLLY_QA_EXEC_TRANSACTION DOLLY_QA_EXEC_MOUNTED)
    add_executable(dolly-unformat-fenced-qa EXCLUDE_FROM_ALL ${dolly_unformat_qa_sources}
      amiga/dolly_maintenance_exec_qa.c amiga/dolly_maintenance_exec_vectors_qa.S)
    target_compile_definitions(dolly-unformat-fenced-qa PRIVATE DOLLY_QA_EXEC_TRANSACTION
      DOLLY_QA_EXEC_MOUNTED DOLLY_QA_EXEC_FENCE)
    add_executable(dolly-unformat-host-anchor-qa EXCLUDE_FROM_ALL ${dolly_unformat_qa_sources}
      amiga/dolly_maintenance_exec_qa.c amiga/dolly_maintenance_host_rpc_qa.c
      amiga/dolly_maintenance_exec_vectors_qa.S)
    target_compile_definitions(dolly-unformat-host-anchor-qa PRIVATE DOLLY_QA_EXEC_TRANSACTION
      DOLLY_QA_EXEC_MOUNTED DOLLY_QA_EXEC_FENCE DOLLY_QA_EXEC_HOST_ANCHOR)
    add_executable(dolly-maintenance-host-probe-qa EXCLUDE_FROM_ALL
      amiga/dolly_maintenance_host_probe_qa.c amiga/dolly_maintenance_host_rpc_qa.c src/dolly_sha256.c)
    target_include_directories(dolly-maintenance-host-probe-qa PRIVATE ${PROJECT_SOURCE_DIR}/include)
    target_compile_options(dolly-maintenance-host-probe-qa PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-maintenance-host-probe-qa PRIVATE -m68000)
    target_link_libraries(dolly-maintenance-host-probe-qa PRIVATE amiga)
    add_executable(dolly-unformat-stock-qa EXCLUDE_FROM_ALL ${dolly_unformat_qa_sources}
      amiga/dolly_maintenance_stock_qa.c amiga/dolly_amiga_partition_scan.c
      amiga/dolly_amiga_source.c src/dolly_io_plan.c)
    target_compile_definitions(dolly-unformat-stock-qa PRIVATE DOLLY_QA_EXEC_TRANSACTION DOLLY_QA_STOCK_TRANSACTION)
    target_compile_options(dolly-unformat-stock-qa PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(dolly-unformat-stock-qa PRIVATE -Wl,--gc-sections)
    target_link_libraries(dolly-unformat-stock-qa PRIVATE dollyamigawrite)
    foreach(qa_target IN ITEMS dolly-unformat-guard-qa dolly-unformat-exec-qa dolly-unformat-mounted-qa dolly-unformat-fenced-qa dolly-unformat-host-anchor-qa dolly-unformat-stock-qa)
      target_include_directories(${qa_target} PRIVATE ${PROJECT_SOURCE_DIR}/include)
      target_compile_options(${qa_target} PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror)
      target_link_options(${qa_target} PRIVATE -m68000)
      target_link_libraries(${qa_target} PRIVATE dollychecksum amiga)
    endforeach()
    # Private two-client message-port test; never included in the release.
    add_executable(dolly-maintenance-endpoint-qa EXCLUDE_FROM_ALL
      amiga/dolly_maintenance_endpoint_qa.c src/dolly_maintenance_lease.c)
    target_include_directories(dolly-maintenance-endpoint-qa PRIVATE ${PROJECT_SOURCE_DIR}/include)
    target_compile_options(dolly-maintenance-endpoint-qa PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-maintenance-endpoint-qa PRIVATE -m68000)
    target_link_libraries(dolly-maintenance-endpoint-qa PRIVATE amiga)
    add_executable(dolly-screen-smoke amiga/dolly_screen_smoke.c)
    target_compile_options(dolly-screen-smoke PRIVATE
      -m68000 -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-screen-smoke PRIVATE -m68000)
    target_link_libraries(dolly-screen-smoke PRIVATE amiga)
    # Private registered Exec device test, with RAM and disposable file modes.
    add_executable(dolly-maintenance-exec-qa EXCLUDE_FROM_ALL
      amiga/dolly_maintenance_exec_qa.c amiga/dolly_maintenance_exec_vectors_qa.S
      src/dolly_maintenance_lease.c src/dolly_maintenance_binding.c
      src/dolly_maintenance_admission.c)
    target_compile_definitions(dolly-maintenance-exec-qa PRIVATE DOLLY_QA_BINDING_PROBE)
    target_include_directories(dolly-maintenance-exec-qa PRIVATE ${PROJECT_SOURCE_DIR}/include)
    target_compile_options(dolly-maintenance-exec-qa PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-maintenance-exec-qa PRIVATE -m68000)
    target_link_libraries(dolly-maintenance-exec-qa PRIVATE amiga)
    function(dolly_native_plugin name)
      set(target dolly-${name}-plugin)
      add_executable(${target} EXCLUDE_FROM_ALL amiga/dolly_${name}_plugin.S
        amiga/dolly_${name}_plugin_runtime.c amiga/dolly_plugin_runtime.c ${ARGN})
      set_target_properties(${target} PROPERTIES OUTPUT_NAME ${name} SUFFIX ".plugin"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/Plugins")
      target_include_directories(${target} PRIVATE ${PROJECT_SOURCE_DIR}/include)
      target_compile_options(${target} PRIVATE -m68000 -ffreestanding -fno-builtin)
      target_link_options(${target} PRIVATE -m68000 -nostdlib -Wl,-e,_dolly_plugin_header)
      target_link_libraries(${target} PRIVATE gcc nix13)
    endfunction()

    # Single native module for the Macintosh filesystem operations.
    dolly_native_plugin(hfs src/dolly_apple_media.c src/dolly_mac_system.c
      src/dolly_hfs_audit.c src/dolly_hfs_resize.c src/dolly_hfs_repair.c src/dolly_hfs_thread_journal.c
      src/dolly_hfs_plus.c src/dolly_hfs_plus_catalog.c
      src/dolly_hfs_standard_layout.c src/dolly_hfs_standard_writer.c src/dolly_sha256.c
      src/dolly_relocation.c src/dolly_relocation_view.c)
    target_compile_options(dolly-hfs-plugin PRIVATE -Os -Wall -Wextra -Wpedantic -Werror
      -ffunction-sections -fdata-sections)
    target_link_options(dolly-hfs-plugin PRIVATE -Wl,--gc-sections)

    dolly_native_plugin(ffs src/dolly_ffs_relocate.c src/dolly_relocation.c src/dolly_relocation_view.c src/dolly_ffs_analyze.c src/dolly_ofs_ffs.c src/dolly_ffs_findings.c src/dolly_format.c)
    target_sources(dolly-ffs-plugin PRIVATE amiga/dolly_ffs_vet_plugin_runtime.c src/dolly_vet_ffs_engine.c
      amiga/dolly_undelete_plugin_runtime.c src/dolly_undelete_engine.c)
    set_property(SOURCE src/dolly_undelete_engine.c APPEND PROPERTY COMPILE_OPTIONS -Os)
    target_compile_definitions(dolly-ffs-plugin PRIVATE DOLLY_UNDELETE_SUMMARY_ONLY)
    target_compile_options(dolly-ffs-plugin PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(dolly-ffs-plugin PRIVATE -Wl,--gc-sections)
    dolly_native_plugin(pfs src/dolly_allocation_probe.c src/dolly_pfs3_resize.c src/dolly_format.c)
    option(DOLLY_QA_PFS_RELOCATION_PREVIEW "Enable read-only PFS relocation preview in the Amiga QA plugin" OFF)
    if(DOLLY_QA_PFS_RELOCATION_PREVIEW)
      target_compile_definitions(dolly-pfs-plugin PRIVATE DOLLY_QA_PFS_RELOCATION_PREVIEW)
    else()
      target_compile_definitions(dolly-pfs-plugin PRIVATE DOLLY_PFS_RELOCATION_WRITER)
    endif()
    target_sources(dolly-pfs-plugin PRIVATE src/dolly_relocation.c src/dolly_relocation_view.c src/dolly_sha256.c)
    dolly_native_plugin(sfs src/dolly_allocation_probe.c src/dolly_format.c
      src/dolly_sfs_shrink_proof.c src/dolly_relocation.c src/dolly_relocation_view.c src/dolly_sha256.c)
    foreach(fs sfs pfs)
      target_sources(dolly-${fs}-plugin PRIVATE amiga/dolly_disk_vet_plugin_runtime.c
        src/dolly_vet_audit_engine.c src/dolly_checksum.c)
    endforeach()
    target_compile_definitions(dolly-sfs-plugin PRIVATE DOLLY_AUDIT_SFS_ONLY DOLLY_SFS_RELOCATION_ENGINE)
    target_compile_definitions(dolly-pfs-plugin PRIVATE DOLLY_AUDIT_PFS_ONLY)
    set_property(SOURCE src/dolly_rdb_rebuild_plan.c APPEND PROPERTY COMPILE_OPTIONS -Os)
    dolly_native_plugin(rdb_recovery src/dolly_rdb_survey.c src/dolly_rdb_rebuild_plan.c)
    target_compile_options(dolly-rdb_recovery-plugin PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(dolly-rdb_recovery-plugin PRIVATE -Wl,--gc-sections)
    # Inventory text generation is not in the timed scan loop.
    set_property(SOURCE src/dolly_inventory_engine.c APPEND PROPERTY COMPILE_OPTIONS -Os)
    dolly_native_plugin(diagnostics src/dolly_surface_engine.c src/dolly_inventory_engine.c)
    target_compile_options(dolly-diagnostics-plugin PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(dolly-diagnostics-plugin PRIVATE -Wl,--gc-sections)
    foreach(target dolly-pfs-plugin dolly-sfs-plugin)
      target_compile_options(${target} PRIVATE -Os -ffunction-sections -fdata-sections)
      target_link_options(${target} PRIVATE -Wl,--gc-sections)
    endforeach()

    # Private ABI-11 PREVIEW-only demo. Not in the GUI or release package.
    add_executable(dolly-sfs-shrink-preview-qa EXCLUDE_FROM_ALL
      amiga/dolly_sfs_shrink_preview_qa.c
      src/dolly_sfs_relocation_preview.c src/dolly_sfs_shrink_proof.c
      src/dolly_vet_audit_engine.c src/dolly_allocation_probe.c src/dolly_checksum.c
      src/dolly_sha256.c src/dolly_relocation.c src/dolly_relocation_view.c
      src/dolly_block_source.c src/dolly_rdb.c)
    target_include_directories(dolly-sfs-shrink-preview-qa PRIVATE ${PROJECT_SOURCE_DIR}/include)
    target_compile_definitions(dolly-sfs-shrink-preview-qa PRIVATE DOLLY_AUDIT_SFS_ONLY DOLLY_SFS_RELOCATION_ENGINE)
    target_compile_options(dolly-sfs-shrink-preview-qa PRIVATE
      -m68000 -Wall -Wextra -Wpedantic -Werror -Os -ffunction-sections -fdata-sections)
    target_link_options(dolly-sfs-shrink-preview-qa PRIVATE -m68000 -Wl,--gc-sections)
    target_link_libraries(dolly-sfs-shrink-preview-qa PRIVATE dollydosargs amiga)

    add_executable(dolly-plugin-probe EXCLUDE_FROM_ALL amiga/dolly_amiga_locale.c amiga/dolly_plugin_probe.c
      amiga/dolly_amiga_plugin_catalog.c src/dolly_plugin_catalog.c src/dolly_block_source.c)
    target_compile_options(dolly-plugin-probe PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-plugin-probe PRIVATE -m68000)
    target_link_libraries(dolly-plugin-probe PRIVATE dollydosargs dollypaths amiga)
    add_dependencies(dolly-plugin-probe dolly-hfs-plugin dolly-ffs-plugin dolly-pfs-plugin dolly-sfs-plugin dolly-diagnostics-plugin dolly-rdb_recovery-plugin)

    add_executable(dolly-ffs-relocation-qa EXCLUDE_FROM_ALL tests/test_amiga_ffs_relocation_probe.c
      amiga/dolly_amiga_locale.c amiga/dolly_amiga_plugin_catalog.c
      src/dolly_plugin_catalog.c src/dolly_block_source.c)
    target_include_directories(dolly-ffs-relocation-qa PRIVATE ${PROJECT_SOURCE_DIR}/amiga)
    target_compile_options(dolly-ffs-relocation-qa PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-ffs-relocation-qa PRIVATE -m68000)
    target_link_libraries(dolly-ffs-relocation-qa PRIVATE dollydosargs dollypaths amiga)
    add_dependencies(dolly-ffs-relocation-qa dolly-ffs-plugin)

    add_executable(dolly-hfs-module-gate-qa EXCLUDE_FROM_ALL amiga/dolly_amiga_locale.c tests/test_amiga_hfs_module_gate.c
      amiga/dolly_amiga_plugin_catalog.c src/dolly_plugin_catalog.c)
    target_include_directories(dolly-hfs-module-gate-qa PRIVATE ${PROJECT_SOURCE_DIR}/amiga)
    target_compile_options(dolly-hfs-module-gate-qa PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror
      -ffunction-sections -fdata-sections)
    target_link_options(dolly-hfs-module-gate-qa PRIVATE -m68000 -Wl,--gc-sections)
    target_link_libraries(dolly-hfs-module-gate-qa PRIVATE dollypaths amiga)
    add_dependencies(dolly-hfs-module-gate-qa dolly-hfs-plugin)

    foreach(hftx_qa dolly-hftx-native-qa dolly-hftx-race-qa)
      add_executable(${hftx_qa} EXCLUDE_FROM_ALL tests/test_amiga_hfs_thread_native.c
        amiga/dolly_amiga_hfs.c amiga/dolly_amiga_hfs_thread.c amiga/dolly_amiga_diagnostic_file.c
        amiga/dolly_amiga_restore_source.c amiga/dolly_amiga_plugin_catalog.c amiga/dolly_amiga_locale.c
        src/dolly_plugin_catalog.c src/dolly_block_source.c)
      target_include_directories(${hftx_qa} PRIVATE ${PROJECT_SOURCE_DIR}/amiga)
      target_compile_options(${hftx_qa} PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror
        -ffunction-sections -fdata-sections)
      target_link_options(${hftx_qa} PRIVATE -m68000 -Wl,--gc-sections)
      target_link_libraries(${hftx_qa} PRIVATE dollypaths dollyrestoresource amiga)
      add_dependencies(${hftx_qa} dolly-hfs-plugin)

    endforeach()
    target_compile_definitions(dolly-hftx-race-qa PRIVATE DOLLY_HFTX_REOPEN_QA)

    add_executable(dolly-operation-qa EXCLUDE_FROM_ALL amiga/dolly_amiga_locale.c amiga/dolly_plugin_probe.c
      amiga/dolly_amiga_plugin_catalog.c src/dolly_plugin_catalog.c src/dolly_block_source.c
      src/dolly_disk_vet.c src/dolly_unformat_ffs.c amiga/dolly_amiga_vet_audit.c src/dolly_rdb.c src/dolly_allocation_probe.c)
    target_compile_definitions(dolly-operation-qa PRIVATE DOLLY_OPERATION_QA)
    target_compile_options(dolly-operation-qa PRIVATE -m68000 -Wall -Wextra -Wpedantic -Werror
      -ffunction-sections -fdata-sections)
    target_link_options(dolly-operation-qa PRIVATE -m68000 -Wl,--gc-sections)
    target_link_libraries(dolly-operation-qa PRIVATE dollydosargs dollypaths dollychecksum amiga)
    add_dependencies(dolly-operation-qa dolly-ffs-plugin)

    add_executable(dolly-vet-module-qa EXCLUDE_FROM_ALL amiga/dolly_amiga_locale.c tests/test_disk_vet.c
      src/dolly_disk_vet.c src/dolly_unformat_ffs.c src/dolly_undelete_engine.c src/dolly_undelete_host.c
      amiga/dolly_amiga_vet_audit.c amiga/dolly_amiga_plugin_catalog.c
      src/dolly_plugin_catalog.c src/dolly_block_source.c src/dolly_rdb.c src/dolly_file_source.c src/dolly_allocation_probe.c)
    target_compile_definitions(dolly-vet-module-qa PRIVATE DOLLY_VET_NATIVE_QA)
    target_compile_options(dolly-vet-module-qa PRIVATE -m68000 -UNDEBUG
      -ffunction-sections -fdata-sections -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-vet-module-qa PRIVATE -m68000 -Wl,--gc-sections)
    target_link_libraries(dolly-vet-module-qa PRIVATE dollypaths dollychecksum amiga)
    add_dependencies(dolly-vet-module-qa dolly-ffs-plugin dolly-sfs-plugin dolly-pfs-plugin)

    add_executable(dolly-vet-module-bench EXCLUDE_FROM_ALL amiga/dolly_amiga_locale.c tests/bench_vet_module_amiga.c
      src/dolly_disk_vet.c src/dolly_unformat_ffs.c amiga/dolly_amiga_vet_audit.c amiga/dolly_amiga_plugin_catalog.c
      src/dolly_plugin_catalog.c src/dolly_block_source.c src/dolly_rdb.c src/dolly_file_source.c)
    target_compile_options(dolly-vet-module-bench PRIVATE -m68000
      -ffunction-sections -fdata-sections -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-vet-module-bench PRIVATE -m68000 -Wl,--gc-sections)
    target_link_libraries(dolly-vet-module-bench PRIVATE dollypaths dollychecksum amiga)
    add_dependencies(dolly-vet-module-bench dolly-ffs-plugin dolly-sfs-plugin dolly-pfs-plugin)

    add_executable(dolly-surface-qa EXCLUDE_FROM_ALL amiga/dolly_amiga_locale.c tests/test_surface_engine.c
      src/dolly_surface_engine.c src/dolly_plugin_catalog.c src/dolly_block_source.c
      amiga/dolly_amiga_plugin_catalog.c)
    target_include_directories(dolly-surface-qa PRIVATE ${PROJECT_SOURCE_DIR}/amiga)
    target_compile_definitions(dolly-surface-qa PRIVATE DOLLY_SURFACE_NATIVE_QA)
    target_compile_options(dolly-surface-qa PRIVATE -m68000 -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-surface-qa PRIVATE -m68000)
    target_link_libraries(dolly-surface-qa PRIVATE dollypaths amiga)
    add_dependencies(dolly-surface-qa dolly-diagnostics-plugin)

    # Dolly also uses this source for allocation previews and volume metadata.
    # Split its sections so the native linker can discard the plugin-only planners.
    set_property(SOURCE src/dolly_allocation_probe.c APPEND PROPERTY
      COMPILE_OPTIONS -ffunction-sections -fdata-sections)

    # Let the native GUI omit host-only and QA entry points. Keep this
    # targeted: sectioning every object increases the size of the Hunk.
    set_property(SOURCE src/dolly_disk_vet.c src/dolly_unformat_selective_txn.c
      src/dolly_unformat_sfs.c src/dolly_unformat_pfs.c src/dolly_unformat_reference_txn.c
      src/dolly_unformat_selection.c src/dolly_dly_reader.c src/dolly_dly_writer.c src/dolly_rdb_review.c
      amiga/dolly_amiga_plugin_catalog.c amiga/dolly_amiga_hfs.c
      amiga/dolly_amiga_physical_catalog.c APPEND PROPERTY
      COMPILE_OPTIONS -ffunction-sections -fdata-sections)

    # Size-optimize GUI setup and inspection, not the sector, decode,
    # scan, transfer, or live progress loops. Keep Debug flags untouched.
    set_property(SOURCE amiga/dolly_amiga_about.c amiga/dolly_amiga_clipboard.c
      amiga/dolly_amiga_endpoint_picker.c amiga/dolly_amiga_fonts.c amiga/dolly_amiga_group_frame.c
      amiga/dolly_amiga_inventory_view.c amiga/dolly_amiga_io_settings.c amiga/dolly_amiga_log_view.c
      amiga/dolly_amiga_prefs.c amiga/dolly_amiga_requester.c amiga/dolly_amiga_scan_options.c
      APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Release>:-Os>")

    # Two concurrent views share a single C99 OperationSession.
    add_executable(dolly-two-window-demo amiga/dolly_two_window_demo.c amiga/dolly_amiga_locale.c amiga/dolly_amiga_about.c amiga/dolly_amiga_progress.c amiga/dolly_amiga_disk_vet.c
      amiga/dolly_amiga_diagnostic_file.c amiga/dolly_amiga_raw_output.c src/dolly_disk_vet.c src/dolly_unformat_ffs.c src/dolly_unformat_ffs_selective.c src/dolly_unformat_selective_txn.c src/dolly_unformat_resume_iff.c src/dolly_sha256.c src/dolly_unformat_selection.c src/dolly_sfs_rescue_hdf.c src/dolly_unformat_sfs.c src/dolly_unformat_pfs.c amiga/dolly_amiga_vet_audit.c
      src/dolly_rdb_review.c src/dolly_rdb_rebuild.c
      amiga/dolly_amiga_plugin_catalog.c src/dolly_plugin_catalog.c
      amiga/dolly_amiga_endpoint_picker.c
      amiga/dolly_amiga_dos_devices.c
      amiga/dolly_amiga_physical_catalog.c
      amiga/dolly_amiga_device_query.c
      amiga/dolly_amiga_partition_scan.c
      amiga/dolly_amiga_inventory_view.c
      amiga/dolly_amiga_surface_scan.c amiga/dolly_amiga_source.c src/dolly_read_salvage.c
      amiga/dolly_amiga_scan_options.c src/dolly_scan_range.c
      amiga/dolly_surface_log.c amiga/dolly_amiga_log_view.c
      amiga/dolly_amiga_clipboard.c amiga/dolly_amiga_image.c
      amiga/dolly_amiga_image_convert.c src/dolly_image_convert_plan.c
      amiga/dolly_amiga_io_settings.c amiga/dolly_amiga_group_frame.c amiga/dolly_amiga_prefs.c amiga/dolly_amiga_fonts.c
      amiga/dolly_amiga_transfer_guard.c src/dolly_format.c src/dolly_clone_names.c
      src/dolly_allocation_probe.c
      amiga/dolly_amiga_destructive.c amiga/dolly_amiga_requester.c amiga/dolly_amiga_frame.c amiga/dolly_operation_pointer.c src/dolly_dlrp.c
      amiga/dolly_amiga_restore_source.c amiga/dolly_amiga_transfer.c amiga/dolly_amiga_hfs.c amiga/dolly_amiga_hfs_thread.c
      src/dolly_restore_check.c src/dolly_rdb.c
      src/dolly_block_source.c src/dolly_io_plan.c
      src/dolly_dly_writer.c src/dolly_dly_reader.c src/dolly_dly_codec.c
      src/dolly_version.c)
    add_dependencies(dolly-two-window-demo dolly-hfs-plugin)
    target_compile_options(dolly-two-window-demo PRIVATE
      -m68000 -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-two-window-demo PRIVATE -m68000 -Wl,--gc-sections)
    target_link_libraries(dolly-two-window-demo PRIVATE
      dollyoperation dollyguimin dollyendpoint dollyamigawrite dollyrestoresource dollychecksum dollypaths amiga)
    target_sources(dolly-two-window-demo PRIVATE
      src/dolly_unformat_reference_txn.c src/dolly_unformat_pfs_patch.c
      src/dolly_unformat_snapshot.c src/dolly_vet_ffs_engine.c)
    if(DOLLY_QA_SHAPESHIFTER_RESIZE)
      target_compile_definitions(dolly-two-window-demo PRIVATE DOLLY_QA_SHAPESHIFTER_RESIZE=1)
    endif()
    # Private disposable HDF controller exercise; not part of a default build.
    # Cross builds can run the optional catalog compiler on the host. A
    # minimal toolchain without Python still builds Dolly with built-in English.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
      function(dolly_make_catalog language source_name output)
        add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${output}"
          COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/make_amiga_catalog.py"
                  "${PROJECT_SOURCE_DIR}/locale/messages.def"
                  "${CMAKE_CURRENT_BINARY_DIR}/${output}" --language "${language}"
          DEPENDS tools/make_amiga_catalog.py locale/messages.def "locale/${source_name}.tsv"
          VERBATIM)
        set(dolly_catalog_outputs ${dolly_catalog_outputs}
            "${CMAKE_CURRENT_BINARY_DIR}/${output}" PARENT_SCOPE)
      endfunction()
      foreach(language polski czech deutsch suomi svenska français italiano)
        dolly_make_catalog("${language}" "${language}" "Catalogs/${language}/Dolly.catalog")
      endforeach()
      dolly_make_catalog("čeština" czech "Catalogs/čeština/Dolly.catalog")
      dolly_make_catalog(czech-e2 czech "CatalogVariants/czech/X-ATO-E2/czech/Dolly.catalog")
      dolly_make_catalog("čeština-e2" czech "CatalogVariants/czech/X-ATO-E2/čeština/Dolly.catalog")
      dolly_make_catalog(polski polski "CatalogVariants/polski/AmigaPL/Dolly.catalog")
      dolly_make_catalog(polski-iso polski "CatalogVariants/polski/ISO-8859-2/Dolly.catalog")
      configure_file(locale/InstallPolishCatalog InstallPolishCatalog COPYONLY)
      add_custom_target(dolly-catalogs ALL DEPENDS ${dolly_catalog_outputs})
      add_dependencies(dolly-two-window-demo dolly-catalogs)
    endif()
    get_target_property(dolly_unformat_gui_sources dolly-two-window-demo SOURCES)
    add_executable(dolly-unformat-device-gui-qa EXCLUDE_FROM_ALL
      ${dolly_unformat_gui_sources} amiga/dolly_maintenance_stock_qa.c)
    target_compile_definitions(dolly-unformat-device-gui-qa PRIVATE
      DOLLY_QA_GUI_UNFORMAT DOLLY_QA_EXEC_TRANSACTION DOLLY_QA_STOCK_TRANSACTION)
    target_compile_options(dolly-unformat-device-gui-qa PRIVATE
      -m68000 -Wall -Wextra -Wpedantic -Werror -ffunction-sections -fdata-sections)
    target_link_options(dolly-unformat-device-gui-qa PRIVATE -m68000 -Wl,--gc-sections)
    target_link_libraries(dolly-unformat-device-gui-qa PRIVATE
      dollyoperation dollyguimin dollyendpoint dollyamigawrite dollyrestoresource dollychecksum dollypaths amiga)
    # Private smoke using the identical native Unformat refusal presenter.
    add_executable(dolly-unformat-notice-qa EXCLUDE_FROM_ALL
      amiga/dolly_unformat_notice_qa.c amiga/dolly_amiga_requester.c amiga/dolly_amiga_locale.c
      amiga/dolly_amiga_frame.c amiga/dolly_amiga_fonts.c amiga/dolly_amiga_group_frame.c
      amiga/dolly_amiga_io_settings.c src/dolly_maintenance_ata_rdb.c)
    target_compile_options(dolly-unformat-notice-qa PRIVATE
      -m68000 -Wall -Wextra -Wpedantic -Werror -ffunction-sections -fdata-sections)
    target_link_options(dolly-unformat-notice-qa PRIVATE -m68000 -Wl,--gc-sections)
    target_link_libraries(dolly-unformat-notice-qa PRIVATE dollyguimin amiga)

    # M1.23 independent diagnostic: enumerate without device I/O by
    # default; optional "--probe" sends only read-only queries.
    add_executable(dolly-physical-probe amiga/dolly_amiga_physical_probe.c)
    target_compile_options(dolly-physical-probe PRIVATE
      -m68000 -Wall -Wextra -Wpedantic -Werror)
    target_link_options(dolly-physical-probe PRIVATE -m68000)
    target_link_libraries(dolly-physical-probe PRIVATE dollydosargs amiga)
  endif()
  # Portable diagnostic helper: can also be cross-built for AmigaOS.
  add_executable(dolly-dma-advice
    src/dolly_dma_advice_cli.c src/dolly_dma_advice.c src/dolly_dma_policy.c)
  target_link_libraries(dolly-dma-advice PRIVATE dollydosargs)
  target_include_directories(dolly-dma-advice PRIVATE ${PROJECT_SOURCE_DIR}/include)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(dolly-dma-advice PRIVATE -Wall -Wextra -Wpedantic -Werror)
    if(DOLLY_NATIVE_M68000)
      target_compile_options(dolly-dma-advice PRIVATE -m68000)
      target_link_options(dolly-dma-advice PRIVATE -m68000)
    endif()
  endif()
  if(DOLLY_NATIVE_GUI_WATCH)
    add_library(dolly-native-gui-watch STATIC
      amiga/dolly_amiga_pref_notify.c src/dolly_screen_watch.c)
    target_include_directories(dolly-native-gui-watch PRIVATE
      ${PROJECT_SOURCE_DIR}/include)
    if(DOLLY_NATIVE_M68000 AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(dolly-native-gui-watch PRIVATE -m68000)
    endif()
  endif()
  # This also allows a host smoke build; host success is not Amiga validation.
  add_test(NAME native_memory_smoke COMMAND dolly-native-smoke --selftest)
  return()
endif()
# Host contract test for the native adapter. This does not emulate locale.library.
add_executable(test-amiga-locale-adapter tests/test_amiga_locale_adapter.c
  amiga/dolly_amiga_locale.c)
target_include_directories(test-amiga-locale-adapter PRIVATE amiga include tests/locale_stub)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-amiga-locale-adapter PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME amiga_locale_optional_adapter COMMAND test-amiga-locale-adapter)

add_library(dollyprobe STATIC src/dolly_probe.c)
target_include_directories(dollyprobe PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyprobe PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(dolly-inspect src/dolly_inspect.c)
target_link_libraries(dolly-inspect PRIVATE dollydosargs dollyprobe)
enable_testing()
add_executable(test-probe tests/test_probe.c)
target_link_libraries(test-probe PRIVATE dollyprobe)
add_test(NAME file_probe COMMAND test-probe)

# POSIX host backend; AmigaOS device backend will be separate.
add_library(dollyblock STATIC src/dolly_block_source.c src/dolly_file_source.c)
target_include_directories(dollyblock PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyblock PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-block-source tests/test_block_source.c)
target_link_libraries(test-block-source PRIVATE dollyblock)
add_test(NAME block_source COMMAND test-block-source)

# Read-only RDB parser and host inspector.
add_library(dollyrdb STATIC src/dolly_rdb.c)
target_include_directories(dollyrdb PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dollyrdb PUBLIC dollyblock)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyrdb PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-rdb tests/test_rdb.c)
target_link_libraries(test-rdb PRIVATE dollyrdb)
add_test(NAME rdb_read_only COMMAND test-rdb)
add_executable(dolly-rdb src/dolly_rdb_inspect.c src/dolly_rdb_survey.c src/dolly_rdb_history.c)
target_link_libraries(dolly-rdb PRIVATE dollydosargs dollyrdb)
add_executable(test-rdb-survey tests/test_rdb_survey.c src/dolly_rdb_survey.c)
target_link_libraries(test-rdb-survey PRIVATE dollyblock)
add_test(NAME rdb_survey_core_read_only COMMAND test-rdb-survey)
add_executable(test-rdb-rebuild tests/test_rdb_rebuild.c src/dolly_rdb_rebuild.c src/dolly_rdb_survey.c src/dolly_checksum.c
  src/dolly_rdb_rebuild_plan.c src/dolly_rdb_rebuild_host.c)
target_link_libraries(test-rdb-rebuild PRIVATE dollyrdb)
add_test(NAME rdb_rebuild_export_and_safe_write COMMAND test-rdb-rebuild)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-rdb-rebuild PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
add_executable(test-rdb-review tests/test_rdb_review.c src/dolly_rdb_survey.c src/dolly_rdb_review.c)
target_link_libraries(test-rdb-review PRIVATE dollyblock)
add_test(NAME rdb_part_review_requires_explicit_consent COMMAND test-rdb-review)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-rdb-review PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-rdb-survey PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()


# Safe, read-only MBR primary partition scan and nested 0x76 RDB discovery.
add_library(dollymap STATIC src/dolly_partition_map.c)
target_include_directories(dollymap PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dollymap PUBLIC dollyrdb)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollymap PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-partition-map tests/test_partition_map.c)
target_link_libraries(test-partition-map PRIVATE dollymap)
add_test(NAME partition_map_read_only COMMAND test-partition-map)

# Plan device reads independently from actual driver backends.
add_library(dollyioplan STATIC src/dolly_io_plan.c)
target_include_directories(dollyioplan PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyioplan PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-io-plan tests/test_io_plan.c)
target_link_libraries(test-io-plan PRIVATE dollyioplan)
add_test(NAME io_64bit_planning COMMAND test-io-plan)
add_executable(test-block-target tests/test_block_target.c)
target_link_libraries(test-block-target PRIVATE dollyblocktarget)
add_test(NAME verified_bounded_write COMMAND test-block-target)

add_executable(test-restore-source tests/test_restore_source.c src/dolly_restore_check.c)
target_link_libraries(test-restore-source PRIVATE dollyrestoresource dollyrdb)
add_test(NAME restore_source_geometry COMMAND test-restore-source)

add_executable(test-hfs-shapeshifter tests/test_hfs_shapeshifter_transfer.c amiga/dolly_hfs_plugin_runtime.c
  src/dolly_hfs_plus_catalog.c src/dolly_hfs_standard_layout.c src/dolly_hfs_standard_writer.c)
target_link_libraries(test-hfs-shapeshifter PRIVATE dollyshape dollyrdb dollyblocktarget dollysha256 dollyhfsthread)
add_test(NAME hfs_shapeshifter_bounded_roundtrip COMMAND test-hfs-shapeshifter)
add_executable(test-hfs-wrapper-bitmap tests/test_hfs_wrapper_bitmap.c src/dolly_hfs_plus.c)
target_link_libraries(test-hfs-wrapper-bitmap PRIVATE dollyblock)
add_test(NAME hfs_wrapper_bitmap_boundaries COMMAND test-hfs-wrapper-bitmap)
add_executable(test-hfs-classic-bitmap tests/test_hfs_classic_bitmap.c)
target_link_libraries(test-hfs-classic-bitmap PRIVATE dollyhfsaudit dollyblock)
add_test(NAME hfs_classic_bitmap_boundaries COMMAND test-hfs-classic-bitmap)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-hfs-shapeshifter PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
  target_compile_options(test-hfs-wrapper-bitmap PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
  target_compile_options(test-hfs-classic-bitmap PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
endif()

add_executable(test-dlrp tests/test_dlrp.c src/dolly_dlrp.c src/dolly_checksum.c)
target_include_directories(test-dlrp PRIVATE ${PROJECT_SOURCE_DIR}/include)
add_test(NAME dlrp_iff_serialization COMMAND test-dlrp)

# Fake Exec API catches adapter mistakes on host. This is NOT a 68000 build.
add_executable(test-amiga-mock tests/test_amiga_device_mock.c
  tests/amiga_mock/amiga_mock_exec.c amiga/dolly_amiga_source.c)
target_compile_definitions(test-amiga-mock PRIVATE DOLLY_AMIGA_MOCK)
target_include_directories(test-amiga-mock PRIVATE
  ${PROJECT_SOURCE_DIR}/tests/amiga_mock ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/amiga)
target_link_libraries(test-amiga-mock PRIVATE dollyblock dollyioplan dollydma)
add_test(NAME amiga_exec_mock COMMAND test-amiga-mock)
add_executable(test-read-salvage tests/test_read_salvage.c src/dolly_read_salvage.c)
target_include_directories(test-read-salvage PRIVATE ${PROJECT_SOURCE_DIR}/include)
add_test(NAME read_salvage COMMAND test-read-salvage)
add_executable(test-amiga-retry-salvage tests/test_amiga_retry_salvage.c
  tests/amiga_mock/amiga_mock_exec.c amiga/dolly_amiga_source.c src/dolly_read_salvage.c)
target_compile_definitions(test-amiga-retry-salvage PRIVATE DOLLY_AMIGA_MOCK)
target_include_directories(test-amiga-retry-salvage PRIVATE
  ${PROJECT_SOURCE_DIR}/tests/amiga_mock ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/amiga)
target_link_libraries(test-amiga-retry-salvage PRIVATE dollyblock dollyioplan dollydma)
target_compile_options(test-amiga-retry-salvage PRIVATE -UNDEBUG)
add_test(NAME amiga_retry_salvage_classification COMMAND test-amiga-retry-salvage)

add_executable(test-amiga-write tests/test_amiga_write_mock.c amiga/dolly_amiga_write.c
  src/dolly_clone_names.c)
target_compile_definitions(test-amiga-write PRIVATE DOLLY_AMIGA_MOCK)
target_include_directories(test-amiga-write PRIVATE
  ${PROJECT_SOURCE_DIR}/tests/amiga_mock ${PROJECT_SOURCE_DIR}/amiga)
target_link_libraries(test-amiga-write PRIVATE dollyblocktarget dollydma dollyioplan)
add_test(NAME amiga_write_exec_mock COMMAND test-amiga-write)

add_executable(test-amiga-raw-output tests/test_amiga_raw_output.c)
target_include_directories(test-amiga-raw-output PRIVATE
  ${PROJECT_SOURCE_DIR}/tests/amiga_mock_raw ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-amiga-raw-output PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
add_test(NAME amiga_raw_output_64bit_guards COMMAND test-amiga-raw-output)

add_executable(test-amiga-read-guard tests/test_amiga_read_guard.c
  amiga/dolly_amiga_transfer_guard.c tests/locale_stub/english.c)
target_include_directories(test-amiga-read-guard PRIVATE
  ${PROJECT_SOURCE_DIR}/tests/amiga_read_guard_mock ${PROJECT_SOURCE_DIR}/amiga)
target_link_libraries(test-amiga-read-guard PRIVATE dollyendpoint)
target_compile_options(test-amiga-read-guard PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
add_test(NAME amiga_inhibit_read_guard COMMAND test-amiga-read-guard)


add_executable(test-surface-log tests/test_surface_log.c amiga/dolly_surface_log.c src/dolly_scan_range.c)
target_include_directories(test-surface-log PRIVATE ${PROJECT_SOURCE_DIR}/amiga)
target_link_libraries(test-surface-log PRIVATE dollyblock)
add_test(NAME surface_log COMMAND test-surface-log)
add_executable(test-surface-engine tests/test_surface_engine.c src/dolly_surface_engine.c)
target_include_directories(test-surface-engine PRIVATE ${PROJECT_SOURCE_DIR}/include)
add_test(NAME surface_scan_engine COMMAND test-surface-engine)
add_executable(test-inventory-engine tests/test_inventory_engine.c src/dolly_inventory_engine.c)
target_include_directories(test-inventory-engine PRIVATE ${PROJECT_SOURCE_DIR}/include)
add_test(NAME inventory_diagnostic_rows COMMAND test-inventory-engine)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-inventory-engine PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-surface-engine PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
endif()

# Strict streaming IFF FORM DOLY envelope inspection.
add_library(dollyiff STATIC src/dolly_iff.c)
target_include_directories(dollyiff PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dollyiff PUBLIC dollyblock)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyiff PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_library(dollydlyreader STATIC src/dolly_dly_reader.c src/dolly_dly_codec.c)
target_link_libraries(dollydlyreader PUBLIC dollyblock PRIVATE dollychecksum)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollydlyreader PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
include(cmake/DollyImage.cmake)
add_executable(dolly-vet src/dolly_vet_inspect.c src/dolly_disk_vet.c src/dolly_unformat_ffs.c src/dolly_vet_ffs_engine.c src/dolly_allocation_probe.c
  src/dolly_vet_audit_host.c src/dolly_vet_audit_engine.c
  src/dolly_undelete_engine.c src/dolly_undelete_host.c)
target_link_libraries(dolly-vet PRIVATE dollydosargs dollyrdb dollyblock dollychecksum)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dolly-vet PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-disk-vet tests/test_disk_vet.c src/dolly_disk_vet.c src/dolly_unformat_ffs.c src/dolly_vet_ffs_engine.c src/dolly_allocation_probe.c
  src/dolly_vet_audit_host.c src/dolly_vet_audit_engine.c
  src/dolly_undelete_engine.c src/dolly_undelete_host.c)
target_sources(test-disk-vet PRIVATE src/dolly_sfs_shrink_proof.c src/dolly_sfs_relocation_preview.c)
target_sources(test-disk-vet PRIVATE amiga/dolly_sfs_plugin_runtime.c src/dolly_format.c)
target_link_libraries(test-disk-vet PRIVATE dollyrdb dollyblock dollychecksum dollyrelocation dollysha256)
target_compile_definitions(test-disk-vet PRIVATE DOLLY_PFS_RELOCATION_HOST_PROOF)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_sources(test-disk-vet PRIVATE tests/dolly_pfs_relocation_host_binding.c)
  target_compile_definitions(test-disk-vet PRIVATE DOLLY_PFS_RELOCATION_HOST_BINDING)
endif()
add_test(NAME disk_vet_readonly_metadata COMMAND test-disk-vet)

add_executable(test-pfs-relocation-plugin tests/test_pfs_relocation_plugin_host.c
  amiga/dolly_pfs_plugin_runtime.c src/dolly_allocation_probe.c src/dolly_pfs3_resize.c src/dolly_format.c)
target_include_directories(test-pfs-relocation-plugin PRIVATE ${PROJECT_SOURCE_DIR}/amiga)
target_compile_definitions(test-pfs-relocation-plugin PRIVATE DOLLY_PFS_RELOCATION_WRITER DOLLY_AUDIT_PFS_ONLY)
target_link_libraries(test-pfs-relocation-plugin PRIVATE dollyblock dollyrelocation dollysha256)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-pfs-relocation-plugin PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
elseif(MSVC)
  target_compile_options(test-pfs-relocation-plugin PRIVATE /UNDEBUG)
endif()
if(Python3_Interpreter_FOUND)
  add_test(NAME pfs_relocation_plugin_progress
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/test_pfs_relocation_progress.py"
      $<TARGET_FILE:test-disk-vet> $<TARGET_FILE:test-pfs-relocation-plugin>)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-disk-vet PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()

add_executable(test-unformat-ffs tests/test_unformat_ffs.c
  src/dolly_disk_vet.c src/dolly_unformat_ffs.c src/dolly_vet_ffs_engine.c src/dolly_allocation_probe.c
  src/dolly_vet_audit_host.c src/dolly_vet_audit_engine.c
  src/dolly_undelete_engine.c src/dolly_undelete_host.c)
target_link_libraries(test-unformat-ffs PRIVATE dollyrdb dollyblock dollychecksum)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-unformat-ffs PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
add_test(NAME unformat_ffs_proof COMMAND test-unformat-ffs)

add_executable(test-unformat-selection tests/test_unformat_selection.c src/dolly_unformat_selection.c)
target_include_directories(test-unformat-selection PRIVATE ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-unformat-selection PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
add_test(NAME unformat_file_review COMMAND test-unformat-selection)

add_executable(test-sfs-rescue-hdf tests/test_sfs_rescue_hdf.c src/dolly_sfs_rescue_hdf.c)
target_include_directories(test-sfs-rescue-hdf PRIVATE ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-sfs-rescue-hdf PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
add_test(NAME sfs_rescue_hdf COMMAND test-sfs-rescue-hdf)

add_executable(test-ffs-analyze tests/test_ffs_analyze.c src/dolly_ffs_analyze.c src/dolly_ofs_ffs.c src/dolly_ffs_findings.c src/dolly_format.c src/dolly_clone_names.c)
target_sources(test-ffs-analyze PRIVATE src/dolly_ffs_relocate.c src/dolly_vet_ffs_engine.c
  src/dolly_relocation.c src/dolly_relocation_view.c
  amiga/dolly_ffs_plugin_runtime.c tests/test_ffs_relocation_grant_host.c)
target_include_directories(test-ffs-analyze PRIVATE ${PROJECT_SOURCE_DIR}/amiga)
target_compile_definitions(test-ffs-analyze PRIVATE DOLLY_TEST_EMBED_FFS_PLUGIN_GRANT)
target_link_libraries(test-ffs-analyze PRIVATE dollyblock dollyblocktarget dollyrestoresource)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-ffs-analyze PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME ffs_bitmap_analysis COMMAND test-ffs-analyze)
add_executable(test-allocation-probe tests/test_allocation_probe.c src/dolly_allocation_probe.c
  src/dolly_pfs3_resize.c src/dolly_format.c)
target_link_libraries(test-allocation-probe PRIVATE dollyblock)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-allocation-probe PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME pfs_sfs_allocation_analysis COMMAND test-allocation-probe)
add_executable(test-iff tests/test_iff.c src/dolly_dly_writer.c)
target_link_libraries(test-iff PRIVATE dollyiff dollydlyreader dollychecksum dollyrestoresource)
add_test(NAME iff_form_doly COMMAND test-iff)
add_executable(test-image-convert-plan tests/test_image_convert_plan.c
  src/dolly_image_convert_plan.c src/dolly_dly_writer.c)
target_link_libraries(test-image-convert-plan PRIVATE dollydlyreader dollychecksum)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-image-convert-plan PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME image_conversion_single_file_limit COMMAND test-image-convert-plan)
add_executable(dolly-iff src/dolly_iff_inspect.c)
target_link_libraries(dolly-iff PRIVATE dollydosargs dollyiff)

# Read-only host CLI for both MBR and nested RDB.
add_executable(dolly-layout src/dolly_layout.c)
target_link_libraries(dolly-layout PRIVATE dollydosargs dollymap)

# Optional Python integration test constructs synthetic files on demand.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME amiga_locale_catalog COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/tests/test_amiga_locale_catalog.py")
  add_test(NAME amiga_locale_release_inventory COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/tools/locale_release_diff.py")
  set_tests_properties(amiga_locale_release_inventory PROPERTIES
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
  add_test(NAME amiga_locale_release_review COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/tests/test_locale_release_review.py")
  add_test(NAME disk_vet_sfs_export_cli COMMAND ${Python3_EXECUTABLE}
    ${PROJECT_SOURCE_DIR}/tests/test_sfs_export_cli.py $<TARGET_FILE:dolly-vet> $<TARGET_FILE:test-disk-vet>)
  add_test(NAME disk_vet_history_cli COMMAND ${Python3_EXECUTABLE}
    ${PROJECT_SOURCE_DIR}/tests/test_vet_history_cli.py $<TARGET_FILE:dolly-vet>)
  add_test(NAME long_ffs_undelete_cli COMMAND ${Python3_EXECUTABLE}
    ${PROJECT_SOURCE_DIR}/tests/test_ffs_long_undelete.py $<TARGET_FILE:dolly-vet> $<TARGET_FILE:test-disk-vet>)
  add_test(NAME rdb_survey_cli COMMAND ${Python3_EXECUTABLE}
    ${PROJECT_SOURCE_DIR}/tests/test_rdb_survey_cli.py $<TARGET_FILE:dolly-rdb>)
  add_test(NAME cli_synthetic_smoke
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/test_cli_smoke.py
      $<TARGET_FILE:dolly-layout> $<TARGET_FILE:dolly-iff>
      $<TARGET_FILE:dolly-inventory> $<TARGET_FILE:dolly-inspect>)
endif()

# Read-only analysis of filesystem de_MaxTransfer (not raw device transfer limit).
add_library(dollymaxtransfer STATIC src/dolly_maxtransfer.c)
target_include_directories(dollymaxtransfer PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollymaxtransfer PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-maxtransfer tests/test_maxtransfer.c)
target_link_libraries(test-maxtransfer PRIVATE dollymaxtransfer)
add_test(NAME maxtransfer_advisory COMMAND test-maxtransfer)
target_link_libraries(dolly-rdb PRIVATE dollymaxtransfer)

# Full layout CLI uses the same MaxTransfer advisory as dolly-rdb.
target_link_libraries(dolly-layout PRIVATE dollymaxtransfer)

# Additional non-destructive audit: cross-check RDB partition and metadata spans.
add_library(dollyrdbaudit STATIC src/dolly_rdb_audit.c)
target_include_directories(dollyrdbaudit PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyrdbaudit PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-rdb-audit tests/test_rdb_audit.c)
target_link_libraries(test-rdb-audit PRIVATE dollyrdbaudit)
add_test(NAME rdb_collision_audit COMMAND test-rdb-audit)
target_link_libraries(dolly-layout PRIVATE dollyrdbaudit)
target_link_libraries(dolly-rdb PRIVATE dollyrdbaudit)

# Deterministic malformed-input stability test (synthetic images only).
add_executable(test-rdb-mutations tests/test_rdb_mutations.c)
target_link_libraries(test-rdb-mutations PRIVATE dollymap)
add_test(NAME rdb_mutation_stability COMMAND test-rdb-mutations)

# Several M0 test cases use assert() both for setup and validation.
# Force assertions on in all GNU/Clang test executables, even Release builds.
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  foreach(dolly_test IN ITEMS test-probe test-block-source test-rdb test-partition-map test-io-plan test-block-target test-restore-source test-dlrp test-amiga-mock test-amiga-write test-iff test-maxtransfer test-rdb-audit test-rdb-mutations)
    target_compile_options(${dolly_test} PRIVATE -UNDEBUG)
  endforeach()
endif()

# Shared field-streaming layer for future Information GUI and host CLI.
add_library(dollyinventory STATIC src/dolly_inventory.c)
target_include_directories(dollyinventory PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyinventory PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-inventory tests/test_inventory.c)
target_link_libraries(test-inventory PRIVATE dollyinventory)
add_test(NAME inventory_streaming COMMAND test-inventory)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-inventory PRIVATE -UNDEBUG)
endif()

# Host-only Information CLI prototype. Later GadTools UI consumes same field stream.
add_executable(dolly-inventory src/dolly_inventory_inspect.c)
target_link_libraries(dolly-inventory PRIVATE dollydosargs dollyinventory dollymap dollymaxtransfer)

# Unified non-destructive notices used by future Information UI.
add_library(dollyinventorynotices STATIC src/dolly_inventory_notices.c)
target_include_directories(dollyinventorynotices PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(dollyinventorynotices PUBLIC dollymaxtransfer dollyrdbaudit)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyinventorynotices PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-inventory-notices tests/test_inventory_notices.c)
target_link_libraries(test-inventory-notices PRIVATE dollyinventorynotices)
add_test(NAME inventory_advisories COMMAND test-inventory-notices)
target_link_libraries(dolly-inventory PRIVATE dollyinventorynotices)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-inventory-notices PRIVATE -UNDEBUG)
endif()

# Pure C99 DMA safety policy: necessary mask/range/alignment checks.
add_library(dollydma STATIC src/dolly_dma_policy.c src/dolly_dma_advice.c)
target_include_directories(dollydma PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollydma PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-dma-policy tests/test_dma_policy.c)
target_link_libraries(test-dma-policy PRIVATE dollydma)
add_test(NAME dma_mask_alignment COMMAND test-dma-policy)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-dma-policy PRIVATE -UNDEBUG)
endif()

# Actionable, localized (legacy ASCII PL/EN) troubleshooting hints.
add_executable(test-dma-advice tests/test_dma_advice.c)
target_link_libraries(test-dma-advice PRIVATE dollydma)
add_test(NAME dma_troubleshooting_catalog COMMAND test-dma-advice)
add_executable(dolly-dma-advice src/dolly_dma_advice_cli.c)
target_link_libraries(dolly-dma-advice PRIVATE dollydosargs dollydma)
if(Python3_Interpreter_FOUND)
  add_test(NAME dma_advice_cli_smoke
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/test_dma_advice_cli.py
      $<TARGET_FILE:dolly-dma-advice>)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-dma-advice PRIVATE -UNDEBUG)
  target_compile_options(dolly-dma-advice PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

# Portable layout preflight for the built-in classic GadTools GUI.
# This only validates geometry; it does not open Intuition windows.
add_library(dollyguilayout STATIC src/dolly_gui_layout.c)
target_include_directories(dollyguilayout PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyguilayout PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-gui-layout tests/test_gui_layout.c)
target_link_libraries(test-gui-layout PRIVATE dollyguilayout)
add_test(NAME gadtools_640x256_font_fallback COMMAND test-gui-layout)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-gui-layout PRIVATE -UNDEBUG)
endif()

# Optional screen/font change coalescing: portable core used by all GUI backends.
# The native DOS StartNotify adapter is in amiga/dolly_amiga_pref_notify.c
# and requires an actual AmigaOS NDK (not part of host builds).
add_library(dollyscreenwatch STATIC src/dolly_screen_watch.c)
target_include_directories(dollyscreenwatch PUBLIC ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyscreenwatch PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(test-screen-watch tests/test_screen_watch.c)
target_link_libraries(test-screen-watch PRIVATE dollyscreenwatch)
add_test(NAME screen_preferences_relayout COMMAND test-screen-watch)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-screen-watch PRIVATE -UNDEBUG)
endif()

# Controller-aware DMA guidance (never activates raw I/O by itself).
target_link_libraries(dollydmadiagnostics PUBLIC dollydma)
add_executable(test-dma-diagnostics tests/test_dma_diagnostics.c)
target_link_libraries(test-dma-diagnostics PRIVATE dollydmadiagnostics)
add_test(NAME sourced_controller_dma_guidance COMMAND test-dma-diagnostics)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollydmadiagnostics PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_compile_options(test-dma-diagnostics PRIVATE -UNDEBUG)
endif()

# Release staging tool verifies both executable and optional asset checksums.
if(Python3_Interpreter_FOUND)
  add_test(NAME release_crc32_manifest
    COMMAND ${Python3_EXECUTABLE}
      ${PROJECT_SOURCE_DIR}/tests/test_release_manifest.py
      ${PROJECT_SOURCE_DIR}/tools/make_release_manifest.py
      ${PROJECT_SOURCE_DIR}/tools/verify_release_manifest.py)
endif()

# Post-link executable CRC slot test; no runtime manifest/launcher required.
if(Python3_Interpreter_FOUND)
  add_test(NAME embedded_crc32_stamp
    COMMAND ${Python3_EXECUTABLE}
      ${PROJECT_SOURCE_DIR}/tests/test_stamp_selfcheck.py
      ${PROJECT_SOURCE_DIR}/tools/stamp_selfcheck.py)
endif()

# Same audited capacity model is displayed in the read-only CLI tools.
target_link_libraries(dolly-layout PRIVATE dollycapacity)
target_link_libraries(dolly-rdb PRIVATE dollycapacity)
target_link_libraries(dolly-inventory PRIVATE dollycapacity)

add_executable(test-sheep-grid tests/test_sheep_grid.c)
target_include_directories(test-sheep-grid PRIVATE ${PROJECT_SOURCE_DIR}/include)
add_test(NAME sheep_grid_full_rows_and_edges COMMAND test-sheep-grid)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-sheep-grid PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
endif()

# PFS/3 reference-assisted Unformat to an exclusive, verified HDF stage.
add_library(dollyunformatpfs STATIC src/dolly_unformat_pfs.c src/dolly_allocation_probe.c)
target_link_libraries(dollyunformatpfs PUBLIC dollyrdb dollyblock dollychecksum)
target_include_directories(dollyunformatpfs PUBLIC ${PROJECT_SOURCE_DIR}/include)
add_executable(test-unformat-pfs tests/test_unformat_pfs.c)
target_link_libraries(test-unformat-pfs PRIVATE dollyunformatpfs)
add_test(NAME unformat_pfs_staging_proof COMMAND test-unformat-pfs)
if(UNIX)
  add_executable(dolly-unformat-pfs src/dolly_unformat_pfs_cli.c)
  target_link_libraries(dolly-unformat-pfs PRIVATE dollyunformatpfs)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(dolly-unformat-pfs PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollyunformatpfs PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_compile_options(test-unformat-pfs PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
if(UNIX AND Python3_Interpreter_FOUND)
  add_test(NAME unformat_pfs_cli_guarded_output
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/test_unformat_pfs_cli.py
      $<TARGET_FILE:dolly-unformat-pfs> $<TARGET_FILE:test-unformat-pfs>)
endif()

# Reference-assisted SFS Unformat, host adapter only.
if(UNIX)
  set(dolly_unformat_sfs_host_sources src/dolly_unformat_sfs_cli.c src/dolly_unformat_sfs.c
    src/dolly_disk_vet.c src/dolly_unformat_ffs.c src/dolly_vet_ffs_engine.c src/dolly_allocation_probe.c
    src/dolly_vet_audit_host.c src/dolly_vet_audit_engine.c)
  add_executable(dolly-unformat-sfs ${dolly_unformat_sfs_host_sources})
  add_executable(dolly-sfs-projection-qa EXCLUDE_FROM_ALL ${dolly_unformat_sfs_host_sources})
  target_compile_definitions(dolly-sfs-projection-qa PRIVATE DOLLY_QA_SFS_PROJECTION=1)
  target_link_libraries(dolly-unformat-sfs PRIVATE dollyrdb dollyblock dollychecksum dollysha256)
  target_link_libraries(dolly-sfs-projection-qa PRIVATE dollyrdb dollyblock dollychecksum dollysha256)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(dolly-unformat-sfs PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_compile_options(dolly-sfs-projection-qa PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
endif()

# Read-only same-geometry OFS/FFS selective Unformat proof (no writer).
add_executable(test-unformat-ffs-selective tests/test_unformat_ffs_selective.c
  src/dolly_unformat_ffs_selective.c src/dolly_unformat_ffs.c src/dolly_disk_vet.c
  src/dolly_vet_ffs_engine.c src/dolly_allocation_probe.c
  src/dolly_vet_audit_host.c src/dolly_vet_audit_engine.c)
target_link_libraries(test-unformat-ffs-selective PRIVATE dollyrdb dollyblock dollychecksum)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-unformat-ffs-selective PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
add_test(NAME unformat_ffs_selective_proof COMMAND test-unformat-ffs-selective)

# Bounded PFS Unformat patch proof; no device adapter.
target_sources(dollyunformatpfs PRIVATE src/dolly_unformat_pfs_patch.c)
add_executable(test-unformat-pfs-patch tests/test_unformat_pfs_patch.c)
target_link_libraries(test-unformat-pfs-patch PRIVATE dollyunformatpfs)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-unformat-pfs-patch PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
if(Python3_Interpreter_FOUND)
  add_test(NAME unformat_pfs_patch_read_only
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/test_unformat_pfs_patch.py
      $<TARGET_FILE:test-unformat-pfs-patch> $<TARGET_FILE:test-unformat-pfs>)
endif()

# Portable SHA-256 for independently approved recovery transaction journals.
add_library(dollysha256 STATIC src/dolly_sha256.c)
target_include_directories(dollysha256 PUBLIC ${PROJECT_SOURCE_DIR}/include)
add_executable(test-sha256 tests/test_sha256.c)
target_link_libraries(test-sha256 PRIVATE dollysha256)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(dollysha256 PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_compile_options(test-sha256 PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
add_test(NAME unformat_sha256_vectors COMMAND test-sha256)

# Selective DOS/1 Unformat portable transaction. No native device adapter.
add_executable(test-unformat-selective-txn tests/test_unformat_selective_txn.c
  src/dolly_unformat_selective_txn.c src/dolly_unformat_resume_iff.c src/dolly_unformat_ffs_selective.c
  src/dolly_unformat_ffs.c src/dolly_disk_vet.c src/dolly_vet_ffs_engine.c src/dolly_undelete_engine.c
  src/dolly_allocation_probe.c src/dolly_vet_audit_host.c src/dolly_vet_audit_engine.c)
target_link_libraries(test-unformat-selective-txn PRIVATE dollyrdb dollyblock dollychecksum dollysha256)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-unformat-selective-txn PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
if(UNIX)
  target_sources(test-unformat-selective-txn PRIVATE src/dolly_maintenance_lease.c
    src/dolly_maintenance_admission.c src/dolly_unformat_device_txn.c)
  target_compile_definitions(test-unformat-selective-txn PRIVATE DOLLY_TEST_MAINTENANCE_POSIX=1)
endif()
add_test(NAME unformat_selective_txn_cold_undo COMMAND test-unformat-selective-txn)

# Reference-assisted SFS/PFS recovery protocol on a mock offline disk only.
add_executable(test-unformat-reference-txn tests/test_unformat_reference_txn.c
  src/dolly_unformat_reference_txn.c src/dolly_unformat_sfs.c src/dolly_unformat_resume_iff.c
  src/dolly_disk_vet.c src/dolly_unformat_ffs.c src/dolly_vet_ffs_engine.c
  src/dolly_vet_audit_host.c src/dolly_vet_audit_engine.c)
target_link_libraries(test-unformat-reference-txn PRIVATE dollyunformatpfs dollysha256)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-unformat-reference-txn PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
if(Python3_Interpreter_FOUND)
  add_test(NAME unformat_reference_offline_transaction
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/test_unformat_reference_txn.py
      $<TARGET_FILE:test-unformat-reference-txn> $<TARGET_FILE:test-unformat-pfs>)
endif()

# Host-only crash model for a persistent RDB PART guard. It performs no device I/O.
if(Python3_Interpreter_FOUND)
  add_test(NAME unformat_part_guard_host_model
    COMMAND ${Python3_EXECUTABLE} -B ${PROJECT_SOURCE_DIR}/tests/test_unformat_part_guard.py)
endif()

# Container-only codec. It does not expose a native write or recovery action.
add_executable(test-unformat-resume-iff tests/test_unformat_resume_iff.c
  src/dolly_unformat_resume_iff.c)
target_link_libraries(test-unformat-resume-iff PRIVATE dollysha256)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-unformat-resume-iff PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
add_test(NAME unformat_resume_iff_container COMMAND test-unformat-resume-iff)

# Private cooperating-controller range gate. No production device adapter.
if(UNIX)
  add_executable(test-maintenance-lease tests/test_maintenance_lease.c src/dolly_maintenance_lease.c)
  target_include_directories(test-maintenance-lease PRIVATE ${PROJECT_SOURCE_DIR}/include)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test-maintenance-lease PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME maintenance_partition_lease COMMAND test-maintenance-lease)
endif()

# Driver-neutral admission preflight only. Not a native write entry point.
if(NOT CMAKE_CROSSCOMPILING)
  add_executable(test-maintenance-admission tests/test_maintenance_admission.c
    src/dolly_maintenance_admission.c)
  target_include_directories(test-maintenance-admission PRIVATE ${PROJECT_SOURCE_DIR}/include)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test-maintenance-admission PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME maintenance_driver_admission COMMAND test-maintenance-admission)
  add_executable(test-maintenance-binding tests/test_maintenance_binding.c
    src/dolly_maintenance_binding.c src/dolly_maintenance_admission.c)
  target_include_directories(test-maintenance-binding PRIVATE ${PROJECT_SOURCE_DIR}/include)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test-maintenance-binding PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME maintenance_driver_readonly_binding COMMAND test-maintenance-binding)
  add_executable(test-maintenance-ata-identity tests/test_maintenance_ata_identity.c
    src/dolly_maintenance_ata_identity.c)
  target_include_directories(test-maintenance-ata-identity PRIVATE ${PROJECT_SOURCE_DIR}/include)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test-maintenance-ata-identity PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME maintenance_ata_wwn_identity COMMAND test-maintenance-ata-identity)

  add_executable(test-maintenance-ata-rdb tests/test_maintenance_ata_rdb.c
    src/dolly_maintenance_ata_rdb.c src/dolly_maintenance_ata_identity.c
    src/dolly_maintenance_admission.c src/dolly_rdb.c src/dolly_block_source.c)
  target_include_directories(test-maintenance-ata-rdb PRIVATE ${PROJECT_SOURCE_DIR}/include)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test-maintenance-ata-rdb PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME maintenance_ata_rdb_identity COMMAND test-maintenance-ata-rdb)

endif()

# Portable external-store protocol tests only; no native adapter or write entry.
if(NOT CMAKE_CROSSCOMPILING)
  add_executable(test-maintenance-fence-store tests/test_maintenance_fence_store.c
    src/dolly_maintenance_fence_store.c src/dolly_maintenance_lease.c)
  target_link_libraries(test-maintenance-fence-store PRIVATE dollysha256)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test-maintenance-fence-store PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME maintenance_external_fence_store COMMAND test-maintenance-fence-store)
endif()

# POSIX restart and same-snapshot rollback negative control. Not shipped.
if(NOT CMAKE_CROSSCOMPILING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(test-maintenance-fence-restart tests/test_maintenance_fence_restart.c
    src/dolly_maintenance_fence_store.c src/dolly_maintenance_lease.c)
  target_link_libraries(test-maintenance-fence-restart PRIVATE dollysha256)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test-maintenance-fence-restart PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME maintenance_external_fence_restart COMMAND test-maintenance-fence-restart)
endif()

# Private QA host authority process tests, no application linkage.
if(Python3_Interpreter_FOUND AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME maintenance_mutable_host_anchor
    COMMAND ${Python3_EXECUTABLE} -B ${PROJECT_SOURCE_DIR}/tests/test_maintenance_anchor_qa.py)
  add_test(NAME maintenance_host_anchor_exchange
    COMMAND ${Python3_EXECUTABLE} -B ${PROJECT_SOURCE_DIR}/tests/test_maintenance_anchor_exchange_qa.py)
endif()

add_executable(test-scsi-cache-report tests/test_scsi_cache_report.c)
target_include_directories(test-scsi-cache-report PRIVATE ${PROJECT_SOURCE_DIR}/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(test-scsi-cache-report PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
add_test(NAME scsi_cache_report_readonly COMMAND test-scsi-cache-report)

add_executable(test-relocation tests/test_relocation.c)
target_link_libraries(test-relocation PRIVATE dollyrelocation)
add_test(NAME verified_block_relocation_plan COMMAND test-relocation)

add_executable(test-relocation-view tests/test_relocation_view.c)
target_link_libraries(test-relocation-view PRIVATE dollyrelocation dollyblock)
add_test(NAME verified_block_relocation_view COMMAND test-relocation-view)

if(NOT DOLLY_NATIVE_ONLY AND Python3_Interpreter_FOUND)
  add_executable(test-hfs-thread-journal tests/test_hfs_thread_journal.c)
  target_link_libraries(test-hfs-thread-journal PRIVATE dollyhfsthread dollyblock)
  add_test(NAME hfs_thread_journal_v1
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_hfs_thread_journal.py
            $<TARGET_FILE:test-hfs-thread-journal>)
endif()
