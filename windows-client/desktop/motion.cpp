#include "ui.h"
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include "macos_ui.h"
#endif
bool Ui::animationsEnabled(){
#ifdef Q_OS_WIN
    BOOL enabled=TRUE;
    return !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0) || enabled;
#else
    return MacUi::animationsEnabled();
#endif
}
