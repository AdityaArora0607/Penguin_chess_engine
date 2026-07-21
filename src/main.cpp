#ifdef __APPLE__

#include "gui.h"

int main() {
    return runChessGui();
}

#else

#include <iostream>

int main() {
    std::cerr << "The graphical interface currently requires macOS.\n";
    return 1;
}

#endif
