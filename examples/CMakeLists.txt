add_executable(spsc_queue_example spsc_queue_example.cpp)
target_link_libraries(spsc_queue_example PRIVATE lobster::core)

add_executable(read_file_data read_file_data.cpp)
target_link_libraries(read_file_data PRIVATE lobster::core lobster::itch)
