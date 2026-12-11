#pragma once
#include <cstdint>

namespace pc
{
	// Fixes the PC script command at ip for 2.11 (timers @32/@33 to @40/@41); its size, or 0 if it couldn't be read
	uint32_t fix_command(uint8_t *ip, uint8_t *end);
}
