#include "fxlibc.h"

int tcc_main(int argc, char **argv);

void user_main(int argc, char **argv)
{
    exit(tcc_main(argc, argv));
}
