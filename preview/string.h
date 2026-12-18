#pragma once
using size_t = __SIZE_TYPE__;
extern "C" int strncmp(const char*,const char*,size_t);
#define memcpy __builtin_memcpy
#define memset __builtin_memset

