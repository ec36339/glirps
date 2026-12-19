# Runs `hello-wav` and compares the SHA-256 of the WAV file it writes with the
# stored value. A mismatch means the sound output changed. Updating the stored
# value is a deliberate change.
#
# Run with -DHELLO_WAV=<executable> -DOUTPUT=<file> -P CheckHash.cmake.

set(expected_sha256 "f675e63266198ea20c5d54f6e84d53e88994348c787fe98b0cff0c6631a70665")

foreach(variable IN ITEMS HELLO_WAV OUTPUT)
	if(NOT DEFINED ${variable})
		message(FATAL_ERROR "${variable} is not set.")
	endif()
endforeach()

# A file left by an earlier run must not satisfy the check.
file(REMOVE "${OUTPUT}")
execute_process(COMMAND "${HELLO_WAV}" "${OUTPUT}" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
	message(FATAL_ERROR "hello-wav failed: ${result}")
endif()

file(SHA256 "${OUTPUT}" actual_sha256)
if(NOT actual_sha256 STREQUAL expected_sha256)
	message(FATAL_ERROR
		"The hash of the hello-wav output changed.\n"
		"  expected: ${expected_sha256}\n"
		"  actual:   ${actual_sha256}")
endif()
