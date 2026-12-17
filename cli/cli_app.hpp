#pragma once

#include <iosfwd>
#include <string>

namespace mtcli {

// Whole command-line application. Exit codes: 0 ok, 1 runtime error or missing
// --preset (without subcommand), 2 `library` finished with pending tracks,
// CLI11 codes (e.g. 105/106/109...) for other parse errors; --help/--version -> 0.
// Parse/usage messages go to out/err. dbPathOverride (tests) replaces the
// default preset-builder database location for `library` subcommands.
int runMain(int argc, char** argv, std::ostream& out, std::ostream& err,
            const std::string& dbPathOverride = {});

} // namespace mtcli
