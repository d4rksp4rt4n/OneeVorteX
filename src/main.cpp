// onechanbara - ReXGlue Recompiled Project

#include <rex/app/title_app.h>

#include "generated/default/onechanbara_init.h"

class OnechanbaraApp : public rex::app::TitleApp {
 public:
  OnechanbaraApp() : TitleApp("onechanbara", kPPCImageConfig) {}
};

REX_TITLE_APP(OnechanbaraApp)
