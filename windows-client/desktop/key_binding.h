#pragma once
#include "interface_text.h"
#include <QtWidgets>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace KeyBinding {
inline const QStringList actions={"mic","camera","screen","members","effects","settings"};
inline QString actionName(int index){
    constexpr UiText::Id names[]={UiText::Id::Microphone,UiText::Id::Camera,UiText::Id::ScreenSharing,UiText::Id::MembersPanel,UiText::Id::BackgroundBlur,UiText::Id::SoundSettings};
    return QString::fromUtf8(UiText::value(names[index]));
}
inline bool modifier(const QString& code){
    return code.startsWith("Control")||code.startsWith("Shift")||code.startsWith("Alt")||code.startsWith("Meta");
}
inline QJsonObject binding(QString code,Qt::KeyboardModifiers keys){
    if(code.isEmpty())return {};
#ifdef Q_OS_MACOS
    // Qt swaps Command and Control by default; the portable profile stores the
    // physical modifier names used by KeyboardEvent.code on every platform.
    const bool control = keys.testFlag(Qt::MetaModifier);
    const bool meta = keys.testFlag(Qt::ControlModifier);
#else
    const bool control = keys.testFlag(Qt::ControlModifier);
    const bool meta = keys.testFlag(Qt::MetaModifier);
#endif
    return {{"code",code},{"ctrl",control&&!code.startsWith("Control")},
        {"shift",keys.testFlag(Qt::ShiftModifier)&&!code.startsWith("Shift")},
        {"alt",keys.testFlag(Qt::AltModifier)&&!code.startsWith("Alt")},
        {"meta",meta&&!code.startsWith("Meta")}};
}
inline QJsonObject defaults(){
    QJsonObject data;
    const QString letters="MVSPBO";
    for(int i=0;i<actions.size();++i)data[actions[i]]=QJsonObject{{"code","Key"+letters.mid(i,1)},{"ctrl",true},{"alt",true},{"shift",false},{"meta",false}};
    return data;
}
#ifdef Q_OS_MACOS
inline const QHash<int,QString>& macPhysicalKeys(){
    // Apple virtual key codes identify physical keys independent of RU/EN layout.
    static const QHash<int,QString> keys={
        {0,"KeyA"},{1,"KeyS"},{2,"KeyD"},{3,"KeyF"},{4,"KeyH"},{5,"KeyG"},{6,"KeyZ"},{7,"KeyX"},
        {8,"KeyC"},{9,"KeyV"},{11,"KeyB"},{12,"KeyQ"},{13,"KeyW"},{14,"KeyE"},{15,"KeyR"},
        {16,"KeyY"},{17,"KeyT"},{18,"Digit1"},{19,"Digit2"},{20,"Digit3"},{21,"Digit4"},
        {22,"Digit6"},{23,"Digit5"},{24,"Equal"},{25,"Digit9"},{26,"Digit7"},{27,"Minus"},
        {28,"Digit8"},{29,"Digit0"},{30,"BracketRight"},{31,"KeyO"},{32,"KeyU"},{33,"BracketLeft"},
        {34,"KeyI"},{35,"KeyP"},{36,"Enter"},{37,"KeyL"},{38,"KeyJ"},{39,"Quote"},{40,"KeyK"},
        {41,"Semicolon"},{42,"Backslash"},{43,"Comma"},{44,"Slash"},{45,"KeyN"},{46,"KeyM"},
        {47,"Period"},{48,"Tab"},{49,"Space"},{50,"Backquote"},{51,"Backspace"},{53,"Escape"},
        {54,"MetaRight"},{55,"MetaLeft"},{56,"ShiftLeft"},{57,"CapsLock"},{58,"AltLeft"},
        {59,"ControlLeft"},{60,"ShiftRight"},{61,"AltRight"},{62,"ControlRight"},{10,"IntlBackslash"},
        {65,"NumpadDecimal"},{67,"NumpadMultiply"},{69,"NumpadAdd"},{71,"NumLock"},
        {75,"NumpadDivide"},{76,"NumpadEnter"},{78,"NumpadSubtract"},{81,"NumpadEqual"},
        {82,"Numpad0"},{83,"Numpad1"},{84,"Numpad2"},{85,"Numpad3"},{86,"Numpad4"},
        {87,"Numpad5"},{88,"Numpad6"},{89,"Numpad7"},{91,"Numpad8"},{92,"Numpad9"},
        {96,"F5"},{97,"F6"},{98,"F7"},{99,"F3"},{100,"F8"},{101,"F9"},{103,"F11"},
        {105,"F13"},{106,"F16"},{107,"F14"},{109,"F10"},{111,"F12"},{113,"F15"},
        {114,"Insert"},{115,"Home"},{116,"PageUp"},{117,"Delete"},{118,"F4"},{119,"End"},
        {120,"F2"},{121,"PageDown"},{122,"F1"},{123,"ArrowLeft"},{124,"ArrowRight"},
        {125,"ArrowDown"},{126,"ArrowUp"},{64,"F17"},{79,"F18"},{80,"F19"},{90,"F20"}
    };
    return keys;
}
#endif
inline QString keyboard(const QKeyEvent& e){
#ifdef Q_OS_MACOS
    if(e.spontaneous() || e.nativeVirtualKey() || e.nativeScanCode()){
        const auto key=macPhysicalKeys().value(int(e.nativeVirtualKey()));
        if(!key.isEmpty())return key;
    }else if(e.key()==Qt::Key_A)return "KeyA"; // Apple key code zero is a valid physical A.
#else
    const auto scan=e.nativeScanCode();
    const int base=scan&255;
    const bool ext=(scan&0xff00)!=0;
    const QString top="QWERTYUIOP",home="ASDFGHJKL",bottom="ZXCVBNM";
    if(base>=0x10&&base<=0x19)return "Key"+top.mid(base-0x10,1);
    if(base>=0x1e&&base<=0x26)return "Key"+home.mid(base-0x1e,1);
    if(base>=0x2c&&base<=0x32)return "Key"+bottom.mid(base-0x2c,1);
    if(base>=2&&base<=11)return "Digit"+QString::number((base-1)%10);
    if(e.key()==Qt::Key_Shift)return base==0x36?"ShiftRight":"ShiftLeft";
    if(e.key()==Qt::Key_Control)return ext?"ControlRight":"ControlLeft";
    if(e.key()==Qt::Key_Alt)return ext?"AltRight":"AltLeft";
    if(e.key()==Qt::Key_Meta)return base==0x5c?"MetaRight":"MetaLeft";
#endif
    if(e.key()==Qt::Key_AltGr||e.modifiers().testFlag(Qt::GroupSwitchModifier))return {};
    if(e.key()>=Qt::Key_F1&&e.key()<=Qt::Key_F24)return "F"+QString::number(1+e.key()-Qt::Key_F1);
    if(e.key()>=Qt::Key_0&&e.key()<=Qt::Key_9)return QString(e.modifiers().testFlag(Qt::KeypadModifier)?"Numpad":"Digit")+QChar(e.key());
    if(e.key()>=Qt::Key_A&&e.key()<=Qt::Key_Z)return "Key"+QString(QChar(e.key()));
#ifndef Q_OS_MACOS
    static const QHash<int,QString> physical={{12,"Minus"},{13,"Equal"},{26,"BracketLeft"},{27,"BracketRight"},
        {39,"Semicolon"},{40,"Quote"},{41,"Backquote"},{43,"Backslash"},{51,"Comma"},{52,"Period"},{86,"IntlBackslash"}};
    if(physical.contains(base))return physical[base];
    if(base==0x35)return ext?"NumpadDivide":"Slash";
#endif
    static const QHash<int,QString> keys={{Qt::Key_Space,"Space"},{Qt::Key_Backspace,"Backspace"},{Qt::Key_Delete,"Delete"},
        {Qt::Key_Insert,"Insert"},{Qt::Key_Home,"Home"},{Qt::Key_End,"End"},{Qt::Key_PageUp,"PageUp"},
        {Qt::Key_PageDown,"PageDown"},{Qt::Key_Left,"ArrowLeft"},{Qt::Key_Right,"ArrowRight"},{Qt::Key_Up,"ArrowUp"},
        {Qt::Key_Down,"ArrowDown"},{Qt::Key_Return,"Enter"},{Qt::Key_Enter,"NumpadEnter"},{Qt::Key_Tab,"Tab"},
        {Qt::Key_Backtab,"Tab"},{Qt::Key_Escape,"Escape"},{Qt::Key_CapsLock,"CapsLock"},{Qt::Key_NumLock,"NumLock"},
        {Qt::Key_ScrollLock,"ScrollLock"},{Qt::Key_Pause,"Pause"},{Qt::Key_Print,"PrintScreen"},{Qt::Key_Menu,"ContextMenu"},
        {Qt::Key_VolumeUp,"AudioVolumeUp"},{Qt::Key_VolumeDown,"AudioVolumeDown"},{Qt::Key_VolumeMute,"AudioVolumeMute"},
        {Qt::Key_MediaPlay,"MediaPlayPause"},{Qt::Key_MediaTogglePlayPause,"MediaPlayPause"},{Qt::Key_MediaNext,"MediaTrackNext"},
        {Qt::Key_MediaPrevious,"MediaTrackPrevious"},{Qt::Key_Asterisk,"NumpadMultiply"},{Qt::Key_Plus,"NumpadAdd"},
        {Qt::Key_Minus,"NumpadSubtract"},{Qt::Key_Period,"NumpadDecimal"}};
    return keys.value(e.key());
}
inline QString mouse(Qt::MouseButton button){return button==Qt::BackButton?"Mouse4":button==Qt::ForwardButton?"Mouse5":QString();}
inline QString label(QJsonObject b){
    if(b.isEmpty())return UiText::Unassigned();
    QString code=b["code"].toString();
    const QMap<QString,QString> keys={{"Slash","/"},{"Backslash","\\"},{"Semicolon",";"},{"Quote","'"},{"Backquote",QString(QChar(96))},
        {"BracketLeft","["},{"BracketRight","]"},{"Minus","−"},{"Equal","="},{"Comma",","},{"Period","."},{"Space",UiText::Space()},
        {"ArrowUp","↑"},{"ArrowDown","↓"},{"ArrowLeft","←"},{"ArrowRight","→"},
        {"ControlLeft",UiText::LeftCtrl()},{"ControlRight",UiText::RightCtrl()},{"AltLeft",UiText::LeftAlt()},{"AltRight",UiText::RightAlt()},
        {"ShiftLeft",UiText::LeftShift()},{"ShiftRight",UiText::RightShift()},{"MetaLeft",UiText::Left()},{"MetaRight",UiText::Right()}};
    if(keys.contains(code))code=keys[code];
    else code.replace(QRegularExpression("^(Key|Digit)"),"").replace(QRegularExpression("^Mouse"),UiText::Mouse()).replace(QRegularExpression("^Numpad"),"Num ");
    QStringList parts;
    if(b["ctrl"].toBool())parts<<"Ctrl";if(b["alt"].toBool())parts<<"Alt";
    if(b["shift"].toBool())parts<<"Shift";if(b["meta"].toBool())parts<<"⌘";
    parts<<code;return parts.join(" + ");
}
inline bool editing(QWidget* w){
    for(;w;w=w->parentWidget())
        if(qobject_cast<QLineEdit*>(w)||qobject_cast<QPlainTextEdit*>(w)||qobject_cast<QTextEdit*>(w)||
           qobject_cast<QComboBox*>(w)||qobject_cast<QAbstractSpinBox*>(w)||w->property("captureButton").toBool())return true;
    return false;
}
}
