set(assets "${OUTPUT_DIRECTORY}/assets")
set(cpp_preview "${OUTPUT_DIRECTORY}/cpp-preview.bin")
set(python_preview "${OUTPUT_DIRECTORY}/python-preview.bin")

execute_process(COMMAND "${ARCHIVE_FIXTURE}" "${GAME}" "${assets}"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${PREPARE_TOOL}" --game "${GAME}" --output "${cpp_preview}"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${PYTHON}" -B "${PYTHON_PREPARE}" "${assets}" --output "${python_preview}"
    COMMAND_ERROR_IS_FATAL ANY)

execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${cpp_preview}" "${python_preview}"
    RESULT_VARIABLE compare_result)
if(NOT compare_result STREQUAL "0")
    message(FATAL_ERROR "Python and C++ VAP1 output differs: ${compare_result}")
endif()

file(SHA256 "${cpp_preview}" preview_digest)
if(NOT preview_digest STREQUAL "372ab7c7fc49d487f60477163c2ec6e9e89496dd39f49d86de1dda1fa914134b")
    message(FATAL_ERROR "Generated preview.bin differs from the verified legacy preview")
endif()
execute_process(COMMAND "${PREVIEW_TESTS}" "${cpp_preview}"
    COMMAND_ERROR_IS_FATAL ANY)