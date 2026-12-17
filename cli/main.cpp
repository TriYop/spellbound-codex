#include "cli_app.hpp"

#include <iostream>

int main(int argc, char** argv) {
    return mtcli::runMain(argc, argv, std::cout, std::cerr);
}
