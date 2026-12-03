#pragma once

// Commands that need no display (probe, new, info, frame, presets, export,
// skill install), so scripts and agents can drive A1Edit.
namespace cli {
bool handles(int argc, char *argv[]);
int run(int argc, char *argv[]);
}
