#ifndef LL_PRISM_AUTOHIDE_H
#define LL_PRISM_AUTOHIDE_H

#include "stdtypes.h"

class LLViewerWindow;

namespace PrismAutoHide
{
    void update(LLViewerWindow* window, bool ui_handled_hover, bool mouse_in_window);
    F32 getHUDRevealFactor();
    F32 getUIRevealFactor();
    void getHUDSlideOffset(F32 aspect_ratio, F32& out_dx, F32& out_dy);
    void renderIndicator(LLViewerWindow* window);
}

#endif // LL_PRISM_AUTOHIDE_H
