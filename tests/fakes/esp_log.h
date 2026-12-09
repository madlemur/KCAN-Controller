#pragma once
#include <cstdio>
#define ESP_LOGE(tag, ...) do { (void)(tag); std::fprintf(stderr, __VA_ARGS__); } while (0)
#define ESP_LOGW(tag, ...) do { (void)(tag); std::fprintf(stderr, __VA_ARGS__); } while (0)
