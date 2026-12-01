#pragma once
#include <QString>

// Shared unchanged production stylesheet, also used by modal layout regression tests.
inline QString desktopStyleSheet(){return QStringLiteral(
        "QWidget{background:#080808;color:#ededed;font-size:14px} QLabel{background:transparent}"
        "QPushButton,QLineEdit,QComboBox{background:#202020;border:1px solid #333;border-radius:10px;padding:9px 12px}"
        "QPushButton:hover{background:#303030} QPushButton:disabled{color:#777} QLineEdit:focus{border-color:#aaa}"
        "QPushButton#primary{background:#ededed;color:#151515;font-weight:500} QPushButton#primary:disabled{color:#777}"
        "QListWidget{background:#101010;border:0;padding:5px} QListWidget::item{padding:8px;border-radius:8px}"
        "QListWidget::item:selected{background:#303030;color:white} QWidget#sidebar{background:#101010}"
        "QMenu{background:#202020} QMenu::item:selected{background:#444}");}
