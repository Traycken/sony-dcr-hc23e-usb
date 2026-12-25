cmake_minimum_required(VERSION 3.20)
project(sony_dcr_usb LANGUAGES CXX)

add_executable(sony-usb-tool
    src/main.cpp
)

target_compile_features(sony-usb-tool PRIVATE cxx_std_17)
target_compile_definitions(sony-usb-tool PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(sony-usb-tool PRIVATE setupapi winusb ole32 propsys)

if(MSVC)
    target_compile_options(sony-usb-tool PRIVATE /W4 /permissive- /EHsc)
endif()

install(TARGETS sony-usb-tool RUNTIME DESTINATION bin)
