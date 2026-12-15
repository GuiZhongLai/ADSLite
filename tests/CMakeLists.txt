add_executable(test_init_routing_ex test_init_routing_ex.cpp)
target_link_libraries(test_init_routing_ex PRIVATE ADSLite::ADSLite)
if(MSVC)
    target_compile_options(test_init_routing_ex PRIVATE /utf-8)
endif()

add_test(NAME test_init_routing_ex COMMAND test_init_routing_ex)
