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
	uint32_t near_value(const void *p);	// core.cpp: pointers PC scripts can subtract
	ptr near_ptr(uint32_t v);
	void *near_alloc(size_t size);
	void near_pool_init();
	void *near_block(size_t size);
	bool near_free(void *p);
}
