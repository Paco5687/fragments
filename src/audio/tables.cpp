#include "audio/tables.h"

#include <math.h>

namespace fr {

float g_sine_table[kSineTableSize + 1];

void init_tables() {
    static bool ready = false;
    if (ready) return;
    for (int i = 0; i <= kSineTableSize; ++i)
        g_sine_table[i] = sinf((float)i * (2.0f * (float)M_PI / (float)kSineTableSize));
    ready = true;
}

}  // namespace fr
