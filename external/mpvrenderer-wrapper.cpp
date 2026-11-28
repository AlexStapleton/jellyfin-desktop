// Wrapper to inject Qt Wayland compatibility for Qt < 6.5
#include "qt-wayland-compat.h"
#include <QLoggingCategory>

// Older Qt headers only provide the externally visible logging category macro.
#ifndef Q_STATIC_LOGGING_CATEGORY
#define Q_STATIC_LOGGING_CATEGORY(name, ...) static Q_LOGGING_CATEGORY(name, __VA_ARGS__)
#endif

#include "mpvqt/src/mpvrenderer.cpp"
