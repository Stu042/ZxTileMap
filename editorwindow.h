#pragma once

#include "tileplacement.h"

#include <functional>
#include <optional>
#include <QtWidgets>

class TileCanvas;
class MapCanvas;

class EditorWindow : public QMainWindow {
public:
    EditorWindow();

private:
    enum class Transform { MirrorX, MirrorY, Clockwise, Counterclockwise };
    enum class MapTool { Pencil, Rectangle, Fill, Select, Paste };
    struct SavedGroup {
        TileGroup tiles;
        bool rotated = false;
    };
    struct TileCopy {
        Tile tile;
        std::array<bool, 8> flags;
    };
    struct Project {
        std::array<Tile, 512> tiles;
        QList<SavedGroup> groups;
        TileGroup map;
        TileGroup mapClipboard;
        QSize clipboardSize{0, 0};
        std::optional<TilePlacement> copiedPlacement;
        std::optional<TileCopy> copiedTile;
    };

    std::array<Project, 2> projects{};
    TileGroup workingTiles;
    std::optional<QPoint> selectedPlacement;
    int editedGroup = -1;
    int focusedTile = 0;
    bool fillTool = false;
    bool draftRotated = false;
    QList<QPushButton *> editingTools;
    QPushButton *rotateButton{};
    QPushButton *tileGridButton{};
    QListWidget *tiles{};
    QListWidget *groupList{};
    QAction *deletePlacementAction{};
    QPushButton *deletePlacementButton{};
    QStackedWidget *workArea{};
    TileCanvas *tileCanvas{};
    QScrollArea *tileScroll{};
    QShortcut *copyTileShortcut{};
    QShortcut *pasteTileShortcut{};
    QShortcut *copyPlacementShortcut{};
    QShortcut *pastePlacementShortcut{};
    QTableWidget *canvas{};
    MapCanvas *mapCanvas{};
    QWidget *mapToolbar{};
    std::array<QPushButton *, 3> mapToolButtons{};
    QPushButton *mapPasteButton{};
    QPushButton *mapMirrorXButton{};
    QPushButton *mapMirrorYButton{};
    QPushButton *mapRotateButton{};
    MapTool mapTool = MapTool::Pencil;
    std::optional<QPoint> mapDragStart;
    std::optional<QPoint> lastMapStroke;
    int mapBrushTile = 0;
    int mapBrushGroup = -1;
    TilePlacement mapBrushTransform;

    void createMapToolbar(QBoxLayout *layout);
    void setMapTool(MapTool tool);
    void editMap(QPoint point, QEvent::Type type, Qt::MouseButton button);
    TileGroup mapBrush() const;
    void paintMap(QRect area, const TileGroup &brush);
    void fillMap(QPoint start, const TileGroup &brush);
    void copyMap();
    void pasteMap(QPoint point);
    void updateMap();
    void transformMap(Transform operation);
    QStackedWidget *inspectors{};
    QWidget *inspector{};
    QAbstractItemDelegate *canvasDelegate{};
    QAbstractItemDelegate *paletteCanvasDelegate{};
    QWidget *paletteInspector{};
    QLabel *editedColourLabel{};
    std::array<QSlider *, 3> colourSliders{};
    std::array<QLabel *, 3> colourValues{};
    int editedColourIndex = -1;
    std::optional<quint16> copiedColour;
    QPushButton *copyColourButton{};
    QPushButton *pasteColourButton{};
    QShortcut *copyColourShortcut{};
    QShortcut *pasteColourShortcut{};
    std::array<quint16, 256> paletteEntries{};
    QTableWidget *palette{};
    QComboBox *miniPalette{};
    QPushButton *primaryColour{};
    QPushButton *secondaryColour{};
    QLabel *paletteStatus{};
    QLabel *toolStatus{};
    QLabel *positionStatus{};
    std::array<QCheckBox *, 8> flagChecks{};
    std::array<std::array<bool, 8>, 512> tileFlags{};
    int primaryIndex = 255;
    int secondaryIndex = 0;
    bool useMiniPalettes = false;
    int activeEditor = 0;

    QComboBox *tileMode{};
    QSpinBox *mapWidth{};
    QSpinBox *mapHeight{};
    std::array<QLineEdit *, 8> flagNames{};

    void loadProject();
    void saveProject();
    bool readProject(QTextStream &input, QString &error);
    void writeProject(QTextStream &output) const;

    void stub(const QString &action);

    QPushButton *addStubButton(QBoxLayout *layout, const QString &action);

    QPushButton *addButton(QBoxLayout *layout, const QString &label, const std::function<void()> &action);

    QSpinBox *mapDimension(int minimum, const QString &name);

    static void configureGrid(QTableWidget *grid, int cellSize);

    QWidget *createInspector();

    bool eventFilter(QObject *watched, QEvent *event) override;

    QSpinBox *transparentIndex{};

    void populateTiles();

    Project &project();
    const Project &project() const;


    QColor placementColour(const TilePlacement &placement, QPoint pixel) const;
    QImage tileImage(const TilePlacement &placement) const;

    QIcon tileIcon(int id) const;

    QIcon groupIcon(const TileGroup &group) const;

    void refreshGroups();

    bool &rotationState();

    void refreshCanvas();
    void centerCanvas();
    void zoomFromButton(int steps);
    void zoomCanvas(int steps, QPointF anchor);

    void refreshArtwork(const QSet<int> &changed);

    void focusTile(int id);

    void selectTile(int id, bool resetTileEditor = false);

    void selectGroup(int row);

    void togglePlacement(QPoint position);
    TilePlacement placementAt(QPoint pixel) const;

    int &pixelIndex(const TilePlacement &placement, QPoint pixel);

    void paintPixels(QPoint start, int index, bool pressed);

    void clearTile();

    static QPoint transformed(QPoint point, QSize size, Transform operation);

    static void transformPlacement(TilePlacement &placement, Transform operation);
    void transform(Transform operation);

    void saveGroup();

    void removeGroup();
    void deletePlacement();
    void updatePlacementActions();
    TileCopy tileCopy(int id) const;
    void replaceTile(int id, const TileCopy &copy);
    void replacePlacement(QPoint destination, TilePlacement placement);

    inline static const std::array<QPoint, 4> adjacent{
        QPoint(1, 0), QPoint(-1, 0), QPoint(0, 1), QPoint(0, -1)
    };

    TileGroup snappedTiles(const QMimeData *mime, QPoint position) const;

    void dropTiles(const TileGroup &placements);

    QColor paletteColour(int index) const;
    QWidget *createPaletteInspector();
    void updatePaletteInspector();
    void editPaletteComponent(int component, int value);
    void setEditedColour(quint16 value);
    void updatePaletteClipboardActions();

    void showColour(QPushButton *button, int index, int offset);

    int paletteOffset() const;

    void updateColourSelection();

    void showPalette();

    void showEditor(int mode);
};
