#include "../tests/es3_cases_run.h"
#include <stdlib.h>
int main(int argc, char **argv) {
    int stress = argc > 1 && !strcmp(argv[1], "stress"), total;
    int pass = es3_run_cases(1, &total, stress);
    printf("es3 cases%s: %d/%d\n", stress ? " (GC-Stress)" : "", pass, total); return pass != total;
}
