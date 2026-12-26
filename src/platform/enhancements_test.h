/**
 * rct1-sw — M5 Enhancement Self-Test Suite (--test-enhancements).
 */
#pragma once

/* Runs unit & integration checks for all M5 enhancement subsystems:
 *   1. Env parser & defaults-OFF invariant
 *   2. Widescreen 16:9 viewport & inverse touch coordinate math
 *   3. Clean-room Joy-Con tutorial preview generator & tutTextures.xpr hash match
 *   4. Touch-to-virtual-cursor proportional stick & A/B mapping
 *   5. Switch label patch table length/hash invariants (+ XBE check if present)
 * Returns 0 on success, non-zero on failure. */
int rct1sw_run_enhancement_self_tests(const char *xbe_path, const char *game_dir);
