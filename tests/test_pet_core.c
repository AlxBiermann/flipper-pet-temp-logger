#include <stdio.h>
#include "test_pet_decoder.c"
#include "test_pet_history.c"
#include "test_pet_signal.c"
int main(void) {
    test_pet_decoder();
    test_pet_history();
    test_pet_signal();
    puts("pet core behavior tests passed");
    return 0;
}
