#pragma once

// Show the splash screen; run touch calibration when there is none stored or
// the screen is held during start-up.
void ui_start(void);
// Main loop: touch input, link status, rendering. Never returns.
void ui_run(void);
