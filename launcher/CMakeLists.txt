qt_add_executable(${PROJECT_NAME} 
    WIN32
    src/main.cpp
)
# add_executable(Launcher
#     src/main.cpp
# )

# target_include_directories(App 
#     PUBLIC 
#         include
# )

target_link_libraries(${PROJECT_NAME}
    PRIVATE 
        App 
        Qt6::Widgets
        Qt6::Network
        # Qt6::Core
)  

# Leverage modern Qt6 resource compilation
qt_add_resources(${PROJECT_NAME} "target"
    PREFIX "/styles"
    BASE "${CMAKE_SOURCE_DIR}/resources/styles"
    FILES
        "${CMAKE_SOURCE_DIR}/resources/styles/defaultWheel.qss"
        "${CMAKE_SOURCE_DIR}/resources/styles/darkWheel.qss"
        "${CMAKE_SOURCE_DIR}/resources/styles/exampleOverlay.qss"
        "${CMAKE_SOURCE_DIR}/resources/styles/combo-chevron-dark.svg"
        "${CMAKE_SOURCE_DIR}/resources/styles/combo-chevron-light.svg"
)

qt_add_resources(${PROJECT_NAME} "icons"
    PREFIX "/icons"
    BASE "${CMAKE_SOURCE_DIR}/resources"
    FILES
        "${CMAKE_SOURCE_DIR}/resources/wheelTime.png"
        "${CMAKE_SOURCE_DIR}/resources/wheelTime.ico"
)

install(TARGETS ${PROJECT_NAME}
    RUNTIME DESTINATION "."
)
