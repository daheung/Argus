file(GLOB_RECURSE ARGUS_AGENT_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Public/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/Public/*.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Public/*.inl"
    "${CMAKE_CURRENT_SOURCE_DIR}/Private/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/Private/*.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Private/*.inl"
    "${CMAKE_CURRENT_SOURCE_DIR}/Internal/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/Internal/*.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Internal/*.inl"
)
file(GLOB_RECURSE ARGUS_AGENT_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Private/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Internal/*.cpp"
)

add_executable(ArgusAgent ${ARGUS_AGENT_SOURCES} ${ARGUS_AGENT_FILES})

# generate_builtin_detection_rules.py reads the mapping tables at this fixed path.
set(ARGUS_AGENT_MAPPING "${CMAKE_CURRENT_SOURCE_DIR}/Private/Rules.cpp")
set(ARGUS_AGENT_TREE_SOURCES ${ARGUS_AGENT_SOURCES})
list(REMOVE_ITEM ARGUS_AGENT_TREE_SOURCES "${ARGUS_AGENT_MAPPING}")
source_group(
    TREE "${CMAKE_CURRENT_SOURCE_DIR}"
    PREFIX "Source"
    FILES ${ARGUS_AGENT_TREE_SOURCES} ${ARGUS_AGENT_FILES}
)
source_group("Source/Private/PolicyInterpreter" FILES "${ARGUS_AGENT_MAPPING}")

target_include_directories(ArgusAgent PRIVATE
    "${PROJECT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/Private"
)
target_link_libraries(ArgusAgent PRIVATE Argus::Core Shell32 Ole32)

add_executable(ArgusAgentLogTests EXCLUDE_FROM_ALL
    Tests/BinaryLogTests.cpp
    Private/Logging/AgentLog.cpp
    Private/Logging/BinaryLogReader.cpp
    Private/Logging/BinaryLogWriter.cpp
    Private/Logging/LogSerializer.cpp
    Private/Minifilter/FileEvents.cpp
    Private/Minifilter/FileLogWorker.cpp
    Private/Notify/ObjectEvents.cpp
    Private/Notify/ImageThreadEvents.cpp
    Private/Notify/ProcessEvents.cpp
    Private/Notify/RegistryEvents.cpp
)
target_link_libraries(ArgusAgentLogTests PRIVATE Argus::Core Shell32 Ole32)
