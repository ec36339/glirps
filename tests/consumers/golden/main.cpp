// A golden parity test: renders every golden case with this build and compares
// the hashes. It exits with `exit_skipped` if they cannot be compared here.

#include <glirps_golden/golden.hpp>

#include <cstdlib>
#include <print>

int main()
{
	constexpr int exit_skipped = 77;

	bool failed = glirps::golden::cases().empty();
	for (const glirps::golden::Case& golden : glirps::golden::cases())
	{
		const auto actual = glirps::golden::renderCaseHash(golden.name());
		if (!actual)
		{
			std::println("{}: {}", golden.name(), actual.error());
			failed = true;
		}
		else if (glirps::golden::hashes_comparable && *actual != golden.expectedHash())
		{
			std::println("{}: expected 0x{:016x}, actual 0x{:016x}", golden.name(), golden.expectedHash(), *actual);
			failed = true;
		}
	}

	if (failed)
		return EXIT_FAILURE;
	if (!glirps::golden::hashes_comparable)
	{
		std::println("SKIPPED: the stored hashes cannot be compared on this platform");
		return exit_skipped;
	}
	std::println("All {} golden hashes match", glirps::golden::cases().size());
	return EXIT_SUCCESS;
}
