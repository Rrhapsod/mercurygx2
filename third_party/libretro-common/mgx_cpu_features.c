/* MercuryGX2: the decoders ask for SIMD support through libretro-common's
 * cpu_features_get(); this build has none to offer (PowerPC 750 / host
 * tests), so every decoder takes its portable path. */
#include <features/features_cpu.h>
uint64_t cpu_features_get(void) { return 0; }
