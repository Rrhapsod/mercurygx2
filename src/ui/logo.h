// SPDX-License-Identifier: GPL-2.0-only
/* MercuryGX2 identity: the ringed planet of the menu, also used for the
 * WUHB icon and launch images (tools/make_icon.cpp), so all are the same. */
#pragma once
#include "ui/canvas.h"

namespace mercury::ui {

// Planet with its ring in a size x size box at (x, y).
void draw_logo(Canvas &c, int x, int y, int size, unsigned opacity=255);
// Menu background colours (top and bottom of the gradient).
Color background_top();
Color background_bottom();

}
