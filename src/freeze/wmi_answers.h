/*
 * Device-change freeze fix adapted from LEGO Games Freeze Fix.
 * Copyright (c) 2026 pooka-v1. MIT license; see LICENSE-freeze-fix.
 * https://github.com/pooka-v1/lego-games-freeze-fix
 */
#pragma once

/* The game asks WMI for every device each time it looks for controllers. It gets the kept answer instead. */
void installWmiShortcut();
