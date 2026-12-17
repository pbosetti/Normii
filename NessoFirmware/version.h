#pragma once
// Normii's version: the latest vX.Y.Z git tag. The builds define the parts from ../version.py;
// a plain Arduino IDE build gets these defaults.
#ifndef NORMII_VERSION_MAJOR
#define NORMII_VERSION_MAJOR 0
#define NORMII_VERSION_MINOR 0
#define NORMII_VERSION_PATCH 1
#endif

#define NORMII_STR_(x) #x
#define NORMII_STR(x) NORMII_STR_(x)
#define NORMII_VERSION_STRING                                                           \
  NORMII_STR(NORMII_VERSION_MAJOR) "." NORMII_STR(NORMII_VERSION_MINOR) "." NORMII_STR(       \
      NORMII_VERSION_PATCH)
