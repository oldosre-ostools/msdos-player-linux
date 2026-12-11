/*
	Interface between the console core (w32_console.cpp) and its optional
	SDL window front end (w32_window.cpp).
*/

#ifndef W32_CONSOLE_INTERNAL_H
#define W32_CONSOLE_INTERNAL_H

#include "host_window.h"

bool w32con_window_pending(void);

#endif
