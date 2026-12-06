#pragma once

#define CLEO_ANDROID		"CLEO ANDROID"
#define COPYRIGHT			"(C) Alexander Blade"
#define WEBPAGE				"http://dev-c.com"
#define VERSION_CODE_STR 	"2.1.0"
#define VERSION_STR 		CLEO_ANDROID " " VERSION_CODE_STR " arm64"

#include "common.h"

namespace core
{
	uint16_t *GetGxtEntry(LPCSTR name, bool useCustom);
}
