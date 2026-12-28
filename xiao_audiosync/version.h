// Firmware version, set at build time:
//   --build-property "compiler.cpp.extra_flags=-DXAS_VERSION=\"$(git describe --always --dirty)\""
#pragma once
#ifndef XAS_VERSION
#define XAS_VERSION "dev"
#endif
