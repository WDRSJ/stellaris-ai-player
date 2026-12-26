cmake_minimum_required(VERSION 3.20)
project(PlayerRegression LANGUAGES CXX)
if(NOT MSVC OR NOT (CMAKE_SIZEOF_VOID_P EQUAL 8))
    message(FATAL_ERROR "Use MSVC x64 for native regression tests")
endif()

get_filename_component(root "../.." ABSOLUTE)
enable_testing()
# MSVC adds /DNDEBUG to optimized builds by default. Keep assert checks
# in every native suite without a conflicting pair of compiler options.
foreach(config IN ITEMS RELEASE RELWITHDEBINFO MINSIZEREL)
    string(REPLACE "/DNDEBUG" "" CMAKE_CXX_FLAGS_${config} "${CMAKE_CXX_FLAGS_${config}}")
endforeach()
foreach(name IN ITEMS fleet_reobserve tradition_quote system_restrictions paired_protocol)
    add_executable(${name} "${root}/scripts/test_m56_${name}.cpp")
    target_compile_features(${name} PRIVATE cxx_std_20)
    target_compile_options(${name} PRIVATE /utf-8 /EHsc /UNDEBUG /bigobj)
    target_compile_definitions(${name} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(${name} PRIVATE "${root}/bridge/include" "${root}/third_party/nlohmann_json/include")
    if(name STREQUAL "paired_protocol")
        target_compile_definitions(${name} PRIVATE M56_PRODUCTION)
        foreach(scenario IN ITEMS
            discovery
            handshake
            permissions
            subset
            invalid_peer
            ordering
            desync
            grant_drift
            reloaded
            research_rejoin
            research_stop
            post_boundary
            stop_before_post
            interrupted_release
            district_rejoin
            district_cancelled
            district_unrelated
            district_handback
            shipyard
            upgrade
            merge
            reinforce
            duplicate_reinforce
            retired_fleet
            attack_lost
            diplomacy
            event_race
            archive_stream
            pair_visibility
            release_capacity)
            add_test(NAME P1_${scenario} COMMAND paired_protocol ${scenario})
            set_tests_properties(P1_${scenario} PROPERTIES TIMEOUT 45)
        endforeach()
    else()
        add_test(NAME ${name} COMMAND ${name})
        set_tests_properties(${name} PROPERTIES TIMEOUT 45)
    endif()
endforeach()
