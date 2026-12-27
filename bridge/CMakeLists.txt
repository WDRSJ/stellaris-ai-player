set(AI_PROTOCOL_FILE "${PROJECT_SOURCE_DIR}/mcp-server/protocol.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AI_PROTOCOL_FILE}")
file(READ "${AI_PROTOCOL_FILE}" AI_WIRE_SPEC)
string(JSON AI_PROTOCOL_VERSION GET "${AI_WIRE_SPEC}" protocol_version)
string(JSON AI_PIPE_NAME GET "${AI_WIRE_SPEC}" pipe_name)
string(JSON AI_MAX_REQUEST_BYTES GET "${AI_WIRE_SPEC}" max_request_bytes)
string(JSON AI_MAX_RESPONSE_BYTES GET "${AI_WIRE_SPEC}" max_response_bytes)
if(NOT AI_PROTOCOL_VERSION STREQUAL "1" OR NOT AI_PIPE_NAME STREQUAL "stellaris_ai_player_bridge")
    message(FATAL_ERROR "Unsupported AI Player IPC protocol version or pipe name")
endif()
if(NOT AI_MAX_REQUEST_BYTES MATCHES "^[1-9][0-9]*$" OR NOT AI_MAX_RESPONSE_BYTES MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "IPC frame limits must be positive byte counts")
endif()

configure_file(include/ipc/wire_config.hpp.in generated/ipc/wire_config.hpp @ONLY)
enable_language(ASM_MASM)

# The launcher uses LoadLibraryW. A MODULE DLL does not require an import library.
add_library(stellaris_ai_player MODULE
    src/dll_main.cpp
    ../m51/observer.cpp
    ../m51/snapshot.cpp
    src/context/player_context.cpp
    src/core/frame_queue.cpp
    src/core/game_clock.cpp
    src/core/host_session.cpp
    src/core/m56_evidence.cpp
    src/core/native_session.cpp
    src/core/p0.cpp
    src/core/steam_pair.cpp
    src/core/p0_submit.cpp
    src/core/p0_business.cpp
    src/core/p0_effects.cpp
    src/core/strategy.cpp
    src/core/strategy_events.cpp
    src/core/strategy_event_boundary.asm
    src/core/plugin.cpp
    src/core/state_journal.cpp
    src/core/update_journal.cpp
    src/domains/construction_control.cpp
    src/domains/colony_resolver.cpp
    src/domains/colony_statistics.cpp
    src/domains/construction_native.cpp
    src/domains/terraforming.cpp
    src/domains/economy_research.cpp
    src/domains/space.cpp
    src/domains/navigation.cpp
    src/domains/outpost.cpp
    src/domains/special_native.cpp
    src/domains/military.cpp
    src/domains/fleet_group.cpp
    src/domains/fleet_native.cpp
    src/domains/fleet_control.cpp
    src/domains/colonization.cpp
    src/domains/colonizer_build.cpp
    src/domains/empire_control.cpp
    src/domains/government.cpp
    src/domains/spy_orders.cpp
    src/domains/galactic_orders.cpp
    src/domains/template_retrofit.cpp
    src/domains/relics.cpp
    src/domains/discoveries.cpp
    src/domains/archaeology.cpp
    src/domains/field_orders.cpp
    src/domains/diplomatic_action.cpp
    src/domains/diplomatic_inbox.cpp
    src/domains/war_actions.cpp
    src/domains/claims.cpp
    src/domains/event_source.cpp
    src/domains/notifications.cpp
    src/domains/event_chains.cpp
    src/domains/situation_log.cpp
    src/domains/empire_choices.cpp
    src/domains/event_options.cpp
    src/domains/designs.cpp
    src/domains/design_catalog.cpp
    src/domains/design_draft.cpp
    src/domains/armies.cpp
    src/domains/embark.cpp
    src/domains/recruit.cpp
    src/domains/recruit_orders.cpp
    src/domains/invasion.cpp
    src/domains/status.cpp
    src/domains/world.cpp
    src/hooks/present_hook.cpp
    src/hooks/construction_decision.cpp
    src/hooks/research_picker.cpp
    src/ipc/pipe_server.cpp
)
target_compile_features(stellaris_ai_player PRIVATE cxx_std_20)
set_target_properties(stellaris_ai_player PROPERTIES
    CXX_EXTENSIONS OFF
    OUTPUT_NAME stellaris_ai_player
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
target_compile_definitions(stellaris_ai_player PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX M56_PRODUCTION)
set_source_files_properties(src/dll_main.cpp src/core/p0_effects.cpp PROPERTIES COMPILE_OPTIONS /bigobj)
target_compile_options(stellaris_ai_player PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
target_include_directories(stellaris_ai_player PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${PROJECT_SOURCE_DIR}/third_party/nlohmann_json/include"
)
target_link_libraries(stellaris_ai_player PRIVATE minhook d3d11 dxgi advapi32 user32 ole32 shell32)
