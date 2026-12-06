#include "editorwindow.h"

#include <QApplication>

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("ZxTileMap");
    EditorWindow window;
    window.show();
    return app.exec();
}
