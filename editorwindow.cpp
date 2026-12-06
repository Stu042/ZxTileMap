#include "editorwindow.h"

#include "mapcanvas.h"
#include "palettedelegate.h"
#include "tilecanvas.h"
#include "tilelibrary.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace {
constexpr int tileThumbnailSize = 48;
constexpr std::array<int, 8> rgbLevels{0, 36, 73, 109, 146, 182, 219, 255};
constexpr quint16 packColour(int red, int green, int blue) {
    return ((blue & 1) << 8) | (red << 5) | (green << 2) | (blue >> 1);
}

constexpr std::array<int, 3> unpackColour(quint16 value) {
    return {(value >> 5) & 7, (value >> 2) & 7, ((value & 3) << 1) | (value >> 8)};
}

static_assert(packColour(0, 0, 1) == 0x100);
static_assert(packColour(7, 7, 6) == 0x0FF);
constexpr int paletteEditorMode = 2;
constexpr int paletteGridSize = 16;
constexpr int paletteSwatchSize = 34;
constexpr int canvasCellSize = 22;

const std::array<QString, 4> editorNames{
    "Tile Editor", "Tile Map Editor", "Palette Editor", "Collision Mask Editor"
};
}

EditorWindow::EditorWindow() {
    for (int index = 0; index < static_cast<int>(paletteEntries.size()); ++index) {
        const int red = index >> 5;
        const int green = (index >> 2) & 7;
        const int blue = ((index & 3) * 7 + 1) / 3;
        paletteEntries[index] = packColour(red, green, blue);
    }

    resize(1240, 850);
    auto *file = menuBar()->addMenu("&File");
    connect(file->addAction("&Load…", QKeySequence::Open), &QAction::triggered,
            this, [this] { loadProject(); });
    connect(file->addAction("&Save…", QKeySequence::Save), &QAction::triggered,
            this, [this] { saveProject(); });

    auto *central = new QWidget;
    setCentralWidget(central);
    auto *layout = new QVBoxLayout(central);
    auto *modeRow = new QHBoxLayout;
    auto *modes = new QButtonGroup(this);
    for (int i = 0; i < static_cast<int>(editorNames.size()); ++i) {
        auto *button = new QPushButton(editorNames[i]);
        button->setCheckable(true);
        modes->addButton(button, i);
        modeRow->addWidget(button);
    }
    modes->button(0)->setChecked(true);
    connect(modes, &QButtonGroup::idClicked, this, [this](int mode) { showEditor(mode); });
    modeRow->addStretch();
    tileMode = new QComboBox;
    tileMode->addItems({"256 Tile Mode", "512 Tile Mode"});
    modeRow->addWidget(tileMode);
    modeRow->addWidget(new QLabel("Map Size"));
    auto *width = mapWidth = mapDimension(40, "Map width");
    auto *height = mapHeight = mapDimension(32, "Map height");
    modeRow->addWidget(width);
    modeRow->addWidget(new QLabel("×"));
    modeRow->addWidget(height);
    layout->addLayout(modeRow);

    auto *actionRow = new QHBoxLayout;
    auto *tools = new QButtonGroup(this);
    for (const auto *name : {"Pencil", "Fill"}) {
        auto *button = new QPushButton(name);
        button->setCheckable(true);
        tools->addButton(button);
        editingTools.append(button);
        actionRow->addWidget(button);
    }
    tools->buttons().first()->setChecked(true);
    editingTools.append(addButton(actionRow, "Clear", [this] { clearTile(); }));
    copyColourButton = addButton(actionRow, "Copy", [this] {
        copiedColour = paletteEntries[editedColourIndex];
        updatePaletteClipboardActions();
    });
    pasteColourButton = addButton(actionRow, "Paste", [this] {
        setEditedColour(*copiedColour);
    });
    copyColourShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_C), this,
                                      copyColourButton, &QPushButton::click);
    pasteColourShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_V), this,
                                       pasteColourButton, &QPushButton::click);
    actionRow->addStretch();
    editingTools.append(addButton(actionRow, "Mirror X", [this] { transform(Transform::MirrorX); }));
    editingTools.append(addButton(actionRow, "Mirror Y", [this] { transform(Transform::MirrorY); }));
    rotateButton = addButton(actionRow, "Rotate", [this] {
        if (activeEditor != 0) {
            stub("Rotate");
            return;
        }
        const bool checked = rotateButton->isChecked();
        rotationState() = checked;
        transform(checked ? Transform::Clockwise : Transform::Counterclockwise);
    });
    rotateButton->setCheckable(true);
    editingTools.append(rotateButton);
    tileGridButton = new QPushButton("Grid");
    tileGridButton->setCheckable(true);
    tileGridButton->setChecked(true);
    actionRow->addWidget(tileGridButton);
    connect(tileGridButton, &QPushButton::toggled, this, [this](bool visible) {
        tileCanvas->setGridVisible(visible);
    });
    editingTools.append(addButton(actionRow, "Zoom In", [this] { zoomFromButton(1); }));
    editingTools.append(addButton(actionRow, "Zoom Out", [this] { zoomFromButton(-1); }));
    actionRow->addStretch();
    layout->addLayout(actionRow);
    createMapToolbar(layout);

    auto *body = new QSplitter;
    layout->addWidget(body, 1);
    auto *library = new QSplitter(Qt::Vertical);
    body->addWidget(library);
    auto *groups = new QGroupBox("Tile Groups");
    auto *groupLayout = new QVBoxLayout(groups);
    auto *groupActions = new QHBoxLayout;
    addButton(groupActions, "Group", [this] { saveGroup(); });
    addButton(groupActions, "Ungroup", [this] { removeGroup(); });
    deletePlacementAction = new QAction("Delete", this);
    deletePlacementAction->setShortcut(QKeySequence(Qt::Key_Delete));
    addAction(deletePlacementAction);
    connect(deletePlacementAction, &QAction::triggered, this, &EditorWindow::deletePlacement);
    deletePlacementButton = addButton(groupActions, "Delete", [this] { deletePlacementAction->trigger(); });
    deletePlacementButton->setToolTip("Remove the selected tile from the group (Delete)");
    groupActions->addStretch();
    groupLayout->addLayout(groupActions);
    groupList = new TileLibrary("application/x-zxtilemap-group");
    groupLayout->addWidget(groupList);
    library->addWidget(groups);
    auto *tileBox = new QGroupBox("Tiles");
    auto *tileLayout = new QVBoxLayout(tileBox);
    auto *tileLibrary = new TileLibrary("application/x-zxtilemap-tile");
    tiles = tileLibrary;
    tiles->setViewMode(QListView::IconMode);
    tiles->setMovement(QListView::Static);
    tileLibrary->enableSlotCopy([this](int source, int destination) {
        if (source >= 0 && source < tiles->count() && source != destination)
            replaceTile(destination, tileCopy(source));
    });
    tiles->setResizeMode(QListView::Adjust);
    tiles->setGridSize({tileThumbnailSize + 8, tileThumbnailSize + 8});
    tiles->setIconSize({tileThumbnailSize, tileThumbnailSize});
    tiles->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    tileLayout->addWidget(tiles);
    library->addWidget(tileBox);
    library->setSizes({175, 475});

    canvas = new QTableWidget;
    configureGrid(canvas, canvasCellSize);
    canvasDelegate = canvas->itemDelegate();
    paletteCanvasDelegate = new PaletteDelegate(canvas);
    workArea = new QStackedWidget;
    body->addWidget(workArea);
    tileScroll = new QScrollArea;
    tileCanvas = new TileCanvas;
    tileCanvas->layout = &workingTiles;
    tileCanvas->setFocusPolicy(Qt::ClickFocus);
    tileCanvas->colour = [this](const TilePlacement &placement, QPoint pixel) {
        return placementColour(placement, pixel);
    };
    tileCanvas->togglePlacement = [this](QPoint position) { togglePlacement(position); };
    tileCanvas->copyPlacement = [this](QPoint source, QPoint destination) {
        const auto placement = workingTiles.constFind(source);
        if (placement != workingTiles.cend())
            replacePlacement(destination, *placement);
    };
    copyPlacementShortcut = new QShortcut(QKeySequence::Copy, tileScroll, this, [this] {
        project().copiedPlacement = workingTiles.value(*selectedPlacement);
        updatePlacementActions();
        statusBar()->showMessage("Copied tile instance", 4000);
    });
    pastePlacementShortcut = new QShortcut(QKeySequence::Paste, tileScroll, this, [this] {
        replacePlacement(*selectedPlacement, *project().copiedPlacement);
    });
    copyTileShortcut = new QShortcut(QKeySequence::Copy, tiles, this, [this] {
        project().copiedTile = tileCopy(tiles->currentRow());
        updatePlacementActions();
        statusBar()->showMessage("Copied library tile", 4000);
    }, Qt::WidgetWithChildrenShortcut);
    pasteTileShortcut = new QShortcut(QKeySequence::Paste, tiles, this, [this] {
        replaceTile(tiles->currentRow(), *project().copiedTile);
    }, Qt::WidgetWithChildrenShortcut);
    tileCanvas->zoomAt = [this](int delta, QPointF anchor) {
        const int steps = delta > 0 ? qMax(1, delta / 120) : qMin(-1, delta / 120);
        zoomCanvas(steps, anchor);
    };
    tileCanvas->scrollWheel = [this](QWheelEvent *event) {
        auto *viewport = tileScroll->viewport();
        QWheelEvent scrollEvent(tileCanvas->mapTo(viewport, event->position()),
                                event->globalPosition(), event->pixelDelta(), event->angleDelta(),
                                event->buttons(), event->modifiers(), event->phase(),
                                event->inverted(), event->source(), event->pointingDevice());
        QApplication::sendEvent(viewport, &scrollEvent);
        event->setAccepted(scrollEvent.isAccepted());
    };
    tileCanvas->editPixel = [this](QPoint point, Qt::MouseButton button, bool pressed) {
        paintPixels(point, button == Qt::RightButton ? secondaryIndex : primaryIndex, pressed);
    };
    tileCanvas->snapTiles = [this](const QMimeData *mime, QPoint point) {
        return snappedTiles(mime, point);
    };
    tileCanvas->addTiles = [this](const TileGroup &placements) { dropTiles(placements); };
    tileScroll->setWidget(tileCanvas);
    tileScroll->setWidgetResizable(true);
    for (auto *bar : {tileScroll->horizontalScrollBar(), tileScroll->verticalScrollBar()}) {
        connect(bar, &QScrollBar::rangeChanged, this,
                [bar, previousMaximum = bar->maximum()](int, int maximum) mutable {
            const bool wasCentered = qAbs(bar->value() - previousMaximum / 2) <= 1;
            previousMaximum = maximum;
            if (wasCentered)
                bar->setValue(maximum / 2);
        });
    }
    workArea->addWidget(tileScroll);
    workArea->addWidget(canvas);
    mapCanvas = new MapCanvas;
    mapCanvas->image = [this](const TilePlacement &placement) { return tileImage(placement); };
    mapCanvas->placements = [this]() -> const TileGroup & { return project().map; };
    mapCanvas->brushPreview = [this] {
        if (mapTool == MapTool::Select || mapTool == MapTool::Paste)
            return TileGroup{};
        return mapBrush();
    };
    mapCanvas->edit = [this](QPoint point, QEvent::Type type, Qt::MouseButton button) {
        editMap(point, type, button);
    };
    mapCanvas->hover = [this](QPoint point) {
        positionStatus->setText(mapCanvas->bounds().contains(point)
            ? QString("Map Position: %1, %2").arg(point.x()).arg(point.y())
            : QString("Map Position: —"));
    };
    workArea->addWidget(mapCanvas);
    const auto resizeMap = [this, width, height] {
        mapCanvas->setDimensions({width->value(), height->value()});
        mapCanvas->selection = mapCanvas->selection.intersected(mapCanvas->bounds());
        mapCanvas->rectanglePreview = {};
        mapDragStart.reset();
        lastMapStroke.reset();
        updateMap();
    };
    connect(width, &QSpinBox::valueChanged, this, resizeMap);
    connect(height, &QSpinBox::valueChanged, this, resizeMap);
    inspector = createInspector();
    inspectors = new QStackedWidget;
    inspectors->addWidget(inspector);
    paletteInspector = createPaletteInspector();
    inspectors->addWidget(paletteInspector);
    body->addWidget(inspectors);
    body->setStretchFactor(1, 1);
    body->setSizes({280, 650, 270});

    toolStatus = new QLabel("Tool: Pencil");
    paletteStatus = new QLabel;
    positionStatus = new QLabel;
    for (auto *label : {paletteStatus, toolStatus, positionStatus})
        statusBar()->addPermanentWidget(label);
    connect(tools, &QButtonGroup::buttonClicked, this, [this](QAbstractButton *button) {
        fillTool = button->text() == "Fill";
        toolStatus->setText("Tool: " + button->text());
    });
    connect(tileMode, &QComboBox::currentIndexChanged, this, [this](int index) {
        useMiniPalettes = index == 1;
        primaryIndex = useMiniPalettes ? 15 : 255;
        secondaryIndex = 0;
        editedGroup = -1;
        focusedTile = -1;
        populateTiles();
        refreshGroups();
        selectTile(tiles->currentRow(), true);
        showPalette();
        mapBrushTile = tiles->currentRow();
        mapBrushGroup = -1;
        mapCanvas->selection = {};
        if (activeEditor == 1)
            setMapTool(MapTool::Pencil);
        updateMap();
    });
    connect(qApp, &QApplication::focusChanged, this, [this] { updatePlacementActions(); });
    connect(tiles, &QListWidget::currentRowChanged, this, [this](int tile) {
        updatePlacementActions();
        if (tile >= 0 && !QApplication::mouseButtons().testFlag(Qt::LeftButton))
            selectTile(tile);
    });
    connect(tiles, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        selectTile(tiles->row(item));
    });
    connect(groupList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && !QApplication::mouseButtons().testFlag(Qt::LeftButton))
            selectGroup(row);
    });
    connect(groupList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        selectGroup(groupList->row(item));
    });
    connect(canvas, &QTableWidget::cellClicked, this, [this](int, int) {
        if (activeEditor != paletteEditorMode)
            stub(editorNames[activeEditor] + " canvas");
    });
    connect(canvas, &QTableWidget::currentCellChanged, this, [this](int row, int column, int, int) {
        if (activeEditor == paletteEditorMode && row >= 0 && column >= 0) {
            editedColourIndex = row * paletteGridSize + column;
            updatePaletteInspector();
        }
    });
    populateTiles();
    selectTile(tiles->currentRow());
    showPalette();
    showEditor(0);
    statusBar()->showMessage("Ready");
}

void EditorWindow::stub(const QString &action) {
    statusBar()->showMessage(action + " — handler stub", 4000);
}

QPushButton *EditorWindow::addStubButton(QBoxLayout *layout, const QString &action) {
    return addButton(layout, action, [this, action] { stub(action); });
}

QPushButton *EditorWindow::addButton(QBoxLayout *layout, const QString &label, const std::function<void()> &action) {
    auto *button = new QPushButton(label);
    layout->addWidget(button);
    connect(button, &QPushButton::clicked, this, action);
    return button;
}

QSpinBox *EditorWindow::mapDimension(int minimum, const QString &name) {
    auto *spin = new QSpinBox;
    spin->setRange(minimum, std::numeric_limits<int>::max());
    spin->setValue(minimum);
    spin->setAccessibleName(name);
    return spin;
}

void EditorWindow::configureGrid(QTableWidget *grid, const int cellSize) {
    for (auto *header : {grid->horizontalHeader(), grid->verticalHeader()}) {
        header->hide();
        header->setSectionResizeMode(QHeaderView::Fixed);
        header->setMinimumSectionSize(cellSize);
        header->setDefaultSectionSize(cellSize);
    }
    grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
    grid->setMouseTracking(true);
}

QWidget *EditorWindow::createInspector() {
    auto *panel = new QGroupBox("Tile Properties");
    auto *layout = new QVBoxLayout(panel);
    layout->addWidget(new QLabel("Colours"));
    auto *colours = new QHBoxLayout;
    primaryColour = addStubButton(colours, "Primary");
    secondaryColour = addStubButton(colours, "Secondary");
    for (auto *button : {primaryColour, secondaryColour}) {
        button->setAccessibleName(button->text() + " colour");
        button->setText({});
        button->setMinimumHeight(42);
    }
    layout->addLayout(colours);

    auto *properties = new QFormLayout;
    auto *transparent = new QSpinBox;
    transparent->setMaximum(255);
    properties->addRow("Transparent Index", transparent);
    layout->addLayout(properties);
    layout->addWidget(new QLabel("Flags"));
    for (int i = 0; i < 8; ++i) {
        auto *row = new QHBoxLayout;
        auto *name = flagNames[i] = new QLineEdit(QString("Flag %1").arg(i + 1));
        name->setAccessibleName(QString("Flag %1 name").arg(i + 1));
        flagChecks[i] = new QCheckBox;
        flagChecks[i]->setAccessibleName(name->text());
        connect(name, &QLineEdit::textChanged, flagChecks[i], &QCheckBox::setAccessibleName);
        connect(flagChecks[i], &QCheckBox::clicked, this, [this, i](bool checked) {
            const int tile = focusedTile;
            if (tile >= 0)
                tileFlags[tile][i] = checked;
        });
        row->addWidget(name);
        row->addWidget(flagChecks[i]);
        layout->addLayout(row);
    }
    layout->addWidget(new QLabel("Palette"));
    miniPalette = new QComboBox;
    for (int i = 0; i < 16; ++i)
        miniPalette->addItem(QString("Mini Palette %1").arg(i));
    layout->addWidget(miniPalette);
    palette = new QTableWidget;
    configureGrid(palette, 13);
    palette->setSelectionMode(QAbstractItemView::NoSelection);
    palette->setItemDelegate(new PaletteDelegate(palette));
    palette->viewport()->installEventFilter(this);
    palette->setFixedHeight(220);
    layout->addWidget(palette);
    layout->addStretch();
    connect(miniPalette, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (useMiniPalettes && focusedTile >= 0) {
            project().tiles[focusedTile].miniPalette = index;
            refreshArtwork({focusedTile});
        }
        showPalette();
    });
    connect(transparent, &QSpinBox::valueChanged, this, [this] { stub("Set transparent index"); });
    transparentIndex = transparent;
    return panel;
}

bool EditorWindow::eventFilter(QObject *watched, QEvent *event) {
    if (palette && watched == palette->viewport() && event->type() == QEvent::MouseButtonPress) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton || mouse->button() == Qt::RightButton) {
            const auto *swatch = palette->itemAt(mouse->position().toPoint());
            if (swatch) {
                int &index = mouse->button() == Qt::LeftButton ? primaryIndex : secondaryIndex;
                index = swatch->row() * palette->columnCount() + swatch->column();
                updateColourSelection();
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void EditorWindow::populateTiles() {
    const QSignalBlocker blocker(tiles);
    const int selected = tiles->currentRow();
    tiles->clear();
    const int count = useMiniPalettes ? 512 : 256;
    for (int i = 0; i < count; ++i) {
        auto *item = new QListWidgetItem(tileIcon(i), QString{});
        item->setData(Qt::AccessibleTextRole, QString("Tile %1").arg(i));
        tiles->addItem(item);
    }
    tiles->setCurrentRow(qBound(0, selected, count - 1));
}

EditorWindow::Project &EditorWindow::project() { return projects[useMiniPalettes]; }

const EditorWindow::Project &EditorWindow::project() const { return projects[useMiniPalettes]; }


QColor EditorWindow::placementColour(const TilePlacement &placement, QPoint pixel) const {
    const QPoint source = placement.sourcePixel(pixel);
    const auto &tile = project().tiles[placement.id];
    const int mini = placement.miniPalette >= 0 ? placement.miniPalette : tile.miniPalette;
    return paletteColour(tile.pixels[source.y()][source.x()] + (useMiniPalettes ? 16 * mini : 0));
}

QImage EditorWindow::tileImage(const TilePlacement &placement) const {
    QImage image(tileSize, tileSize, QImage::Format_RGB32);
    for (int y = 0; y < tileSize; ++y)
        for (int x = 0; x < tileSize; ++x)
            image.setPixelColor(x, y, placementColour(placement, {x, y}));
    return image;
}

QIcon EditorWindow::tileIcon(int id) const {
    return QPixmap::fromImage(tileImage(TilePlacement{id}).scaled(tileThumbnailSize, tileThumbnailSize));
}

QIcon EditorWindow::groupIcon(const TileGroup &group) const {
    QPixmap preview(tileThumbnailSize, tileThumbnailSize);
    preview.fill(Qt::transparent);
    QPainter painter(&preview);
    const auto size = groupSize(group);
    const qreal scale = static_cast<qreal>(tileThumbnailSize) / qMax(size.width(), size.height());
    for (auto it = group.cbegin(); it != group.cend(); ++it)
        painter.drawImage(QRectF(it.key().x() * scale, it.key().y() * scale, scale, scale),
                          tileImage(it.value()));
    return QIcon(preview);
}

void EditorWindow::refreshGroups() {
    const QSignalBlocker blocker(groupList);
    groupList->clear();
    groupList->setIconSize({tileThumbnailSize, tileThumbnailSize});
    const auto &groups = project().groups;
    for (int i = 0; i < groups.size(); ++i)
        groupList->addItem(new QListWidgetItem(groupIcon(groups[i].tiles), QString("Group %1").arg(i + 1)));
    groupList->setCurrentRow(editedGroup);
}

bool &EditorWindow::rotationState() {
    if (selectedPlacement)
        return workingTiles[*selectedPlacement].rotated;
    if (workingTiles.size() == 1)
        return workingTiles.first().rotated;
    if (editedGroup >= 0)
        return project().groups[editedGroup].rotated;
    return draftRotated;
}

void EditorWindow::refreshCanvas() {
    if (activeEditor == 0)
        rotateButton->setChecked(rotationState());
    updatePlacementActions();
    tileCanvas->selectedPlacement = selectedPlacement;
    tileCanvas->setMinimumSize(tileCanvas->sizeHint());
    tileCanvas->update();
}

void EditorWindow::centerCanvas() {
    for (auto *bar : {tileScroll->horizontalScrollBar(), tileScroll->verticalScrollBar()})
        bar->setValue(bar->maximum() / 2);
}

void EditorWindow::zoomFromButton(int steps) {
    if (activeEditor != 0) {
        stub(steps > 0 ? "Zoom In" : "Zoom Out");
        return;
    }
    const auto *viewport = tileScroll->viewport();
    zoomCanvas(steps, tileCanvas->mapFrom(viewport, viewport->rect().center()));
}

void EditorWindow::zoomCanvas(int steps, QPointF anchor) {
    const int oldSize = tileCanvas->pixelSize();
    const int newSize = qBound(2, oldSize + 4 * steps, 62);
    if (newSize == oldSize)
        return;

    auto *viewport = tileScroll->viewport();
    const QPointF viewportAnchor = tileCanvas->mapTo(viewport, anchor);
    const QPointF scaledAnchor = (anchor - tileCanvas->contentOrigin()) * (qreal(newSize) / oldSize);
    tileCanvas->setPixelSize(newSize);

    auto *horizontal = tileScroll->horizontalScrollBar();
    auto *vertical = tileScroll->verticalScrollBar();
    const QPointF offset = tileCanvas->mapTo(viewport, scaledAnchor + tileCanvas->contentOrigin()) - viewportAnchor;
    horizontal->setValue(horizontal->value() + qRound(offset.x()));
    vertical->setValue(vertical->value() + qRound(offset.y()));
}

void EditorWindow::refreshArtwork(const QSet<int> &changed) {
    for (int id : changed)
        tiles->item(id)->setIcon(tileIcon(id));
    const auto &groups = project().groups;
    for (int i = 0; i < groups.size(); ++i) {
        for (const auto &placement : groups[i].tiles) {
            if (changed.contains(placement.id)) {
                groupList->item(i)->setIcon(groupIcon(groups[i].tiles));
                break;
            }
        }
    }
    refreshCanvas();
}

void EditorWindow::focusTile(int id) {
    if (focusedTile == id)
        return;
    focusedTile = id;
    for (int i = 0; i < 8; ++i)
        flagChecks[i]->setChecked(tileFlags[id][i]);
    if (useMiniPalettes) {
        const QSignalBlocker blocker(miniPalette);
        miniPalette->setCurrentIndex(project().tiles[id].miniPalette);
        showPalette();
    }
}

void EditorWindow::selectTile(int id, bool resetTileEditor) {
    if (mapBrushTile != id || mapBrushGroup >= 0 || resetTileEditor)
        mapBrushTransform = {};
    mapBrushTile = id;
    mapBrushGroup = -1;
    if (activeEditor == 1 && !resetTileEditor) {
        groupList->setCurrentRow(-1);
        mapCanvas->selection = {};
        updateMap();
        return;
    }
    editedGroup = -1;
    groupList->setCurrentRow(-1);
    selectedPlacement.reset();
    draftRotated = false;
    workingTiles = {{QPoint(), TilePlacement{id}}};
    focusTile(id);
    refreshCanvas();
    centerCanvas();
}

void EditorWindow::selectGroup(int row) {
    if (mapBrushGroup != row)
        mapBrushTransform = {};
    mapBrushGroup = row;
    if (activeEditor == 1) {
        tiles->setCurrentRow(-1);
        mapCanvas->selection = {};
        updateMap();
        return;
    }
    editedGroup = row;
    selectedPlacement.reset();
    workingTiles = project().groups[row].tiles;
    focusTile(workingTiles.first().id);
    refreshCanvas();
    centerCanvas();
}

void EditorWindow::togglePlacement(QPoint position) {
    const auto placement = workingTiles.constFind(position);
    if (placement == workingTiles.cend())
        return;
    if (selectedPlacement == position) {
        selectedPlacement.reset();
    } else {
        selectedPlacement = position;
        focusTile(placement->id);
    }
    refreshCanvas();
}

TilePlacement EditorWindow::placementAt(QPoint pixel) const {
    if (pixel.x() < 0 || pixel.y() < 0)
        return {};
    return workingTiles.value({pixel.x() / tileSize, pixel.y() / tileSize});
}

int &EditorWindow::pixelIndex(const TilePlacement &placement, QPoint pixel) {
    const QPoint source = placement.sourcePixel({pixel.x() % tileSize, pixel.y() % tileSize});
    return project().tiles[placement.id].pixels[source.y()][source.x()];
}

void EditorWindow::paintPixels(QPoint start, int index, bool pressed) {
    const auto placement = placementAt(start);
    if (placement.id < 0 || (fillTool && !pressed))
        return;
    focusTile(placement.id);
    QSet<int> changed;
    if (!fillTool) {
        pixelIndex(placement, start) = index;
        changed.insert(placement.id);
    } else {
        const QColor target = placementColour(placement, {start.x() % tileSize, start.y() % tileSize});
        QList<QPoint> pending{start};
        QSet<QPoint> visited;
        while (!pending.isEmpty()) {
            const QPoint point = pending.takeLast();
            const auto tile = placementAt(point);
            if (tile.id < 0 || visited.contains(point) ||
                placementColour(tile, {point.x() % tileSize, point.y() % tileSize}) != target)
                continue;
            visited.insert(point);
            for (QPoint direction : adjacent)
                pending.append(point + direction);
        }
        // Repeated placements share their source pixels. Discover the region before editing.
        for (QPoint point : visited) {
            const auto tile = placementAt(point);
            pixelIndex(tile, point) = index;
            changed.insert(tile.id);
        }
    }
    refreshArtwork(changed);
}

void EditorWindow::clearTile() {
    if (activeEditor != 0) {
        stub("Clear");
        return;
    }
    QSet<int> changed;
    for (const auto &placement : std::as_const(workingTiles)) {
        for (auto &row : project().tiles[placement.id].pixels)
            row.fill(primaryIndex);
        changed.insert(placement.id);
    }
    refreshArtwork(changed);
    statusBar()->showMessage("Cleared with the primary colour", 4000);
}

QPoint EditorWindow::transformed(QPoint point, QSize size, Transform operation) {
    switch (operation) {
    case Transform::MirrorX: return {size.width() - 1 - point.x(), point.y()};
    case Transform::MirrorY: return {point.x(), size.height() - 1 - point.y()};
    case Transform::Clockwise: return {size.height() - 1 - point.y(), point.x()};
    case Transform::Counterclockwise: return {point.y(), size.width() - 1 - point.x()};
    }
    return point;
}

void EditorWindow::transformPlacement(TilePlacement &placement, Transform operation) {
    switch (operation) {
    case Transform::MirrorX: placement.mirror(true); break;
    case Transform::MirrorY: placement.mirror(false); break;
    case Transform::Clockwise: placement.rotate(1); break;
    case Transform::Counterclockwise: placement.rotate(-1); break;
    }
}

void EditorWindow::transform(Transform operation) {
    if (activeEditor != 0) {
        stub("Transform");
        return;
    }
    if (selectedPlacement) {
        transformPlacement(workingTiles[*selectedPlacement], operation);
    } else {
        TileGroup result;
        const auto size = groupSize(workingTiles);
        for (auto it = workingTiles.cbegin(); it != workingTiles.cend(); ++it) {
            auto placement = it.value();
            transformPlacement(placement, operation);
            result.insert(transformed(it.key(), size, operation), placement);
        }
        workingTiles = result;
    }
    if (editedGroup >= 0) {
        project().groups[editedGroup].tiles = workingTiles;
        groupList->item(editedGroup)->setIcon(groupIcon(workingTiles));
    }
    refreshCanvas();
    if (!selectedPlacement)
        centerCanvas();
    statusBar()->showMessage("Transformed selection", 4000);
}

void EditorWindow::saveGroup() {
    if (activeEditor != 0 || workingTiles.size() < 2) {
        statusBar()->showMessage("Place at least two tiles on the Tile Editor canvas to group them", 4000);
        return;
    }
    if (editedGroup < 0) {
        editedGroup = project().groups.size();
        project().groups.append(SavedGroup{workingTiles, draftRotated});
        refreshGroups();
    }
    if (mapBrushGroup != editedGroup)
        mapBrushTransform = {};
    mapBrushGroup = editedGroup;
    statusBar()->showMessage("Group saved", 4000);
}

void EditorWindow::removeGroup() {
    if (activeEditor != 0 || workingTiles.size() < 2)
        return;
    if (editedGroup >= 0)
        project().groups.removeAt(editedGroup);
    const QSignalBlocker blocker(tiles);
    tiles->setCurrentRow(focusedTile);
    selectTile(focusedTile);
    refreshGroups();
    statusBar()->showMessage("Ungrouped tiles", 4000);
}

void EditorWindow::updatePlacementActions() {
    const bool enabled = activeEditor == 0 && selectedPlacement && workingTiles.size() > 1;
    deletePlacementAction->setEnabled(enabled);
    deletePlacementButton->setEnabled(enabled);
    const bool libraryFocused = tiles->hasFocus() || tiles->isAncestorOf(QApplication::focusWidget());
    const bool librarySelected = activeEditor == 0 && tiles->currentRow() >= 0;
    copyTileShortcut->setEnabled(librarySelected);
    pasteTileShortcut->setEnabled(librarySelected && project().copiedTile.has_value());
    copyPlacementShortcut->setEnabled(enabled && !libraryFocused);
    pastePlacementShortcut->setEnabled(enabled && !libraryFocused && project().copiedPlacement.has_value());
}

EditorWindow::TileCopy EditorWindow::tileCopy(int id) const {
    return {project().tiles[id], tileFlags[id]};
}

void EditorWindow::replaceTile(int id, const TileCopy &copy) {
    project().tiles[id] = copy.tile;
    tileFlags[id] = copy.flags;
    if (focusedTile == id) {
        focusedTile = -1;
        focusTile(id);
    }
    refreshArtwork({id});
    mapCanvas->update();
    statusBar()->showMessage("Replaced library tile", 4000);
}

void EditorWindow::replacePlacement(QPoint destination, TilePlacement placement) {
    if (activeEditor != 0 || workingTiles.size() < 2 || !workingTiles.contains(destination))
        return;

    workingTiles[destination] = placement;
    selectedPlacement = destination;
    focusTile(placement.id);
    if (editedGroup >= 0) {
        project().groups[editedGroup].tiles = workingTiles;
        groupList->item(editedGroup)->setIcon(groupIcon(workingTiles));
    }
    refreshCanvas();
    statusBar()->showMessage("Replaced tile instance", 4000);
}

void EditorWindow::deletePlacement() {
    if (!deletePlacementAction->isEnabled())
        return;

    workingTiles.remove(*selectedPlacement);
    selectedPlacement.reset();
    QPoint origin = workingTiles.firstKey();
    for (auto it = workingTiles.cbegin(); it != workingTiles.cend(); ++it)
        origin.setX(qMin(origin.x(), it.key().x()));

    TileGroup remaining;
    for (auto it = workingTiles.cbegin(); it != workingTiles.cend(); ++it)
        remaining.insert(it.key() - origin, it.value());
    workingTiles = std::move(remaining);
    focusTile(workingTiles.first().id);

    if (editedGroup >= 0 && workingTiles.size() == 1) {
        project().groups.removeAt(editedGroup);
        if (mapBrushGroup == editedGroup) {
            mapBrushGroup = -1;
            mapBrushTile = focusedTile;
            mapBrushTransform = {};
        } else if (mapBrushGroup > editedGroup) {
            --mapBrushGroup;
        }
        editedGroup = -1;
        refreshGroups();
        const QSignalBlocker blocker(tiles);
        tiles->setCurrentRow(focusedTile);
    } else if (editedGroup >= 0) {
        project().groups[editedGroup].tiles = workingTiles;
        groupList->item(editedGroup)->setIcon(groupIcon(workingTiles));
    }

    refreshCanvas();
    centerCanvas();
    statusBar()->showMessage("Removed tile from group", 4000);
}

TileGroup EditorWindow::snappedTiles(const QMimeData *mime, QPoint position) const {
    TileGroup incoming;
    if (mime->hasFormat("application/x-zxtilemap-tile")) {
        bool valid;
        const int id = mime->data("application/x-zxtilemap-tile").toInt(&valid);
        if (!valid || id < 0 || id >= tiles->count())
            return {};
        incoming.insert(QPoint(), TilePlacement{id});
    } else {
        bool valid;
        const int id = mime->data("application/x-zxtilemap-group").toInt(&valid);
        if (!valid || id < 0 || id >= project().groups.size())
            return {};
        incoming = project().groups[id].tiles;
    }
    const QPoint anchor = incoming.firstKey();
    const QPointF target = QPointF(position) / tileCanvas->tileExtent() - QPointF(0.5, 0.5) - anchor;
    QSet<QPoint> candidates;
    for (auto existing = workingTiles.cbegin(); existing != workingTiles.cend(); ++existing) {
        for (QPoint direction : adjacent) {
            const auto neighbour = existing.key() + direction;
            if (workingTiles.contains(neighbour))
                continue;
            for (auto added = incoming.cbegin(); added != incoming.cend(); ++added)
                candidates.insert(neighbour - added.key());
        }
    }
    qreal closest = std::numeric_limits<qreal>::max();
    QPoint offset;
    // Consider the nearest translation that touches the current layout without overlapping.
    for (QPoint candidate : candidates) {
        const QPointF delta = target - candidate;
        const qreal distance = QPointF::dotProduct(delta, delta);
        if (distance > closest || (distance == closest && !(candidate < offset)))
            continue;
        bool overlaps = false;
        for (auto added = incoming.cbegin(); added != incoming.cend() && !overlaps; ++added)
            overlaps = workingTiles.contains(added.key() + candidate);
        if (!overlaps) {
            closest = distance;
            offset = candidate;
        }
    }
    if (closest == std::numeric_limits<qreal>::max())
        return {};

    TileGroup placements;
    for (auto it = incoming.cbegin(); it != incoming.cend(); ++it)
        placements.insert(it.key() + offset, it.value());
    return placements;
}

void EditorWindow::dropTiles(const TileGroup &placements) {
    TileGroup combined = workingTiles;
    combined.insert(placements);
    QPoint origin;
    for (auto it = combined.cbegin(); it != combined.cend(); ++it) {
        origin.setX(qMin(origin.x(), it.key().x()));
        origin.setY(qMin(origin.y(), it.key().y()));
    }
    workingTiles.clear();
    for (auto it = combined.cbegin(); it != combined.cend(); ++it)
        workingTiles.insert(it.key() - origin, it.value());
    if (selectedPlacement)
        *selectedPlacement -= origin;
    editedGroup = -1;
    draftRotated = false;
    groupList->setCurrentRow(-1);
    refreshCanvas();
    centerCanvas();
    statusBar()->showMessage("Tiles placed. Click Group to save the layout.", 4000);
}

QColor EditorWindow::paletteColour(int index) const {
    const auto [red, green, blue] = unpackColour(paletteEntries[index]);
    return QColor::fromRgb(rgbLevels[red], rgbLevels[green], rgbLevels[blue]);
}

void EditorWindow::showColour(QPushButton *button, int index, int offset) {
    button->setStyleSheet(QString("background-color: %1;").arg(paletteColour(offset + index).name()));
    button->setToolTip(QString("%1 (index %2)").arg(button->accessibleName()).arg(index));
}

int EditorWindow::paletteOffset() const {
    return useMiniPalettes ? miniPalette->currentIndex() * 16 : 0;
}

void EditorWindow::updateColourSelection() {
    showColour(primaryColour, primaryIndex, paletteOffset());
    showColour(secondaryColour, secondaryIndex, paletteOffset());
    const int columns = palette->columnCount();
    for (int row = 0; row < palette->rowCount(); ++row) {
        for (int col = 0; col < columns; ++col) {
            auto *swatch = palette->item(row, col);
            const int index = row * columns + col;
            swatch->setData(PaletteDelegate::primaryColourRole, index == primaryIndex);
            swatch->setData(PaletteDelegate::secondaryColourRole, index == secondaryIndex);
        }
    }
}

void EditorWindow::showPalette() {
    miniPalette->setVisible(useMiniPalettes);
    transparentIndex->setMaximum(useMiniPalettes ? 15 : 255);
    const int gridSize = useMiniPalettes ? 4 : 16;
    const auto resizeMode = useMiniPalettes ? QHeaderView::Stretch : QHeaderView::Fixed;
    palette->horizontalHeader()->setSectionResizeMode(resizeMode);
    palette->verticalHeader()->setSectionResizeMode(resizeMode);
    const int offset = paletteOffset();
    palette->clearContents();
    palette->setRowCount(gridSize);
    palette->setColumnCount(gridSize);
    if (!useMiniPalettes) {
        for (auto *header : {palette->horizontalHeader(), palette->verticalHeader()})
            for (int section = 0; section < gridSize; ++section)
                header->resizeSection(section, header->defaultSectionSize());
    }
    for (int row = 0; row < gridSize; ++row) {
        for (int col = 0; col < gridSize; ++col) {
            const int index = offset + row * gridSize + col;
            auto *swatch = new QTableWidgetItem;
            swatch->setBackground(paletteColour(index));
            swatch->setToolTip(QString("Palette index %1").arg(index));
            palette->setItem(row, col, swatch);
        }
    }
    updateColourSelection();
    paletteStatus->setText(useMiniPalettes ? miniPalette->currentText() : "Full Palette");
}

void EditorWindow::showEditor(int mode) {
    activeEditor = mode;
    updatePlacementActions();
    if (mode == 0) {
        const QSignalBlocker tileBlocker(tiles);
        const QSignalBlocker groupBlocker(groupList);
        tiles->setCurrentRow(focusedTile);
        groupList->setCurrentRow(editedGroup);
    }
    mapToolbar->setVisible(mode == 1);
    tileGridButton->setVisible(mode == 0);
    for (auto *button : editingTools)
        button->setVisible(mode != paletteEditorMode && mode != 1);
    copyColourButton->setVisible(mode == paletteEditorMode);
    pasteColourButton->setVisible(mode == paletteEditorMode);
    updatePaletteClipboardActions();
    setWindowTitle("ZxTileMap - " + editorNames[mode]);
    inspectors->setCurrentWidget(mode == paletteEditorMode ? paletteInspector : inspector);
    inspectors->setVisible(mode == 0 || mode == paletteEditorMode);
    positionStatus->setVisible(mode == 1);
    workArea->setCurrentWidget(mode == 1 ? static_cast<QWidget *>(mapCanvas)
                                        : mode == 0 ? static_cast<QWidget *>(tileScroll) : canvas);
    if (mode == 1) {
        const QSignalBlocker tileBlocker(tiles);
        const QSignalBlocker groupBlocker(groupList);
        tiles->setCurrentRow(mapBrushGroup < 0 ? mapBrushTile : -1);
        groupList->setCurrentRow(mapBrushGroup);
        setMapTool(mapTool);
        updateMap();
        statusBar()->showMessage(editorNames[mode]);
        return;
    }
    toolStatus->setText(fillTool ? "Tool: Fill" : "Tool: Pencil");
    rotateButton->setCheckable(mode == 0);
    if (mode == 0) {
        rotateButton->setChecked(rotationState());
        return;
    }
    positionStatus->setText("Map Position: —");
    const QSignalBlocker blocker(canvas);
    canvas->clear();
    canvas->setItemDelegate(mode == paletteEditorMode ? paletteCanvasDelegate : canvasDelegate);
    canvas->setSelectionMode(mode == paletteEditorMode ? QAbstractItemView::SingleSelection
                                                       : QAbstractItemView::NoSelection);
    const int rows = mode == paletteEditorMode ? paletteGridSize : 8;
    const int columns = mode == paletteEditorMode ? paletteGridSize : 8;
    canvas->setRowCount(rows);
    canvas->setColumnCount(columns);
    const int cellSize = mode == paletteEditorMode ? paletteSwatchSize : canvasCellSize;
    for (auto *header : {canvas->horizontalHeader(), canvas->verticalHeader()}) {
        header->setDefaultSectionSize(cellSize);
        for (int section = 0; section < header->count(); ++section)
            header->resizeSection(section, cellSize);
    }
    for (int row = 0; row < rows; ++row)
        for (int col = 0; col < columns; ++col) {
            auto *item = new QTableWidgetItem;
            if (mode == paletteEditorMode) {
                const int index = row * columns + col;
                item->setBackground(paletteColour(index));
                const auto label = QString("Palette index %1").arg(index);
                item->setToolTip(label);
                item->setData(Qt::AccessibleTextRole, label);
            }
            canvas->setItem(row, col, item);
        }
    if (mode == paletteEditorMode) {
        if (editedColourIndex >= 0)
            canvas->setCurrentCell(editedColourIndex / columns, editedColourIndex % columns);
        else
            canvas->setCurrentItem(nullptr);
        updatePaletteInspector();
    }
    canvas->setAccessibleName(editorNames[mode] + " canvas");
    statusBar()->showMessage(editorNames[mode]);
}

QWidget *EditorWindow::createPaletteInspector() {
    auto *panel = new QGroupBox("Palette Colour");
    auto *layout = new QVBoxLayout(panel);
    editedColourLabel = new QLabel("Select a palette colour");
    layout->addWidget(editedColourLabel);

    auto *form = new QFormLayout;
    const std::array<QString, 3> names{"Red", "Green", "Blue"};
    for (int component = 0; component < 3; ++component) {
        auto *row = new QHBoxLayout;
        auto *slider = new QSlider(Qt::Horizontal);
        slider->setRange(0, 7);
        slider->setPageStep(1);
        slider->setAccessibleName(names[component]);
        colourSliders[component] = slider;
        colourValues[component] = new QLabel;
        row->addWidget(slider);
        row->addWidget(colourValues[component]);
        form->addRow(names[component], row);
        connect(slider, &QSlider::valueChanged, this, [this, component](int value) {
            editPaletteComponent(component, value);
        });
    }
    layout->addLayout(form);
    layout->addStretch();
    return panel;
}

void EditorWindow::updatePaletteClipboardActions() {
    const bool canCopy = activeEditor == paletteEditorMode && editedColourIndex >= 0;
    const bool canPaste = canCopy && copiedColour.has_value();
    copyColourButton->setEnabled(canCopy);
    copyColourShortcut->setEnabled(canCopy);
    pasteColourButton->setEnabled(canPaste);
    pasteColourShortcut->setEnabled(canPaste);
}

void EditorWindow::updatePaletteInspector() {
    updatePaletteClipboardActions();
    const bool selected = editedColourIndex >= 0;
    if (selected) {
        const auto packedHex = QString("%1").arg(paletteEntries[editedColourIndex], 3, 16, QLatin1Char('0'));
        editedColourLabel->setText(QString("Palette index %1 (%2)\n9-bit RGB  0x%3")
                                     .arg(editedColourIndex)
                                     .arg(paletteColour(editedColourIndex).name().toUpper())
                                     .arg(packedHex.toUpper()));
    }
    for (int component = 0; component < 3; ++component) {
        auto *slider = colourSliders[component];
        slider->setEnabled(selected);
        if (selected) {
            const int value = unpackColour(paletteEntries[editedColourIndex])[component];
            const QSignalBlocker blocker(slider);
            slider->setValue(value);
            colourValues[component]->setNum(value);
        }
    }
}

void EditorWindow::editPaletteComponent(int component, int value) {
    if (editedColourIndex < 0)
        return;

    auto components = unpackColour(paletteEntries[editedColourIndex]);
    components[component] = value;
    setEditedColour(packColour(components[0], components[1], components[2]));
}

void EditorWindow::setEditedColour(quint16 value) {
    paletteEntries[editedColourIndex] = value;
    canvas->item(editedColourIndex / paletteGridSize, editedColourIndex % paletteGridSize)
        ->setBackground(paletteColour(editedColourIndex));
    updatePaletteInspector();
    showPalette();

    QSet<int> changed;
    for (int id = 0; id < tiles->count(); ++id) {
        const auto &tile = project().tiles[id];
        const int offset = useMiniPalettes ? tile.miniPalette * 16 : 0;
        for (const auto &row : tile.pixels) {
            if (std::find(row.begin(), row.end(), editedColourIndex - offset) != row.end()) {
                changed.insert(id);
                break;
            }
        }
    }
    refreshArtwork(changed);
}

void EditorWindow::createMapToolbar(QBoxLayout *layout) {
    mapToolbar = new QWidget;
    auto *row = new QHBoxLayout(mapToolbar);
    row->setContentsMargins(0, 0, 0, 0);
    auto *tools = new QButtonGroup(mapToolbar);
    const auto shortcut = [this](QPushButton *button, const QKeySequence &key) {
        new QShortcut(key, mapToolbar, button, &QPushButton::click);
    };
    const auto addTool = [&](MapTool tool, const QString &name, const QKeySequence &key) {
        auto *button = addButton(row, name, [this, tool] { setMapTool(tool); });
        button->setCheckable(true);
        tools->addButton(button);
        mapToolButtons[static_cast<int>(tool)] = button;
        shortcut(button, key);
    };
    addTool(MapTool::Pencil, "Pencil", QKeySequence(Qt::Key_P));
    addTool(MapTool::Rectangle, "Rectangle", QKeySequence(Qt::Key_R));
    auto *copy = addButton(row, "Copy", [this] { copyMap(); });
    copy->setToolTip("Copy the selection, or drag an area to copy. Right-drag to select an area.");
    shortcut(copy, QKeySequence(Qt::CTRL | Qt::Key_C));
    mapPasteButton = addButton(row, "Paste", [this] { setMapTool(MapTool::Paste); });
    mapPasteButton->setToolTip("Click a map cell to place the copied area");
    shortcut(mapPasteButton, QKeySequence(Qt::CTRL | Qt::Key_V));
    addTool(MapTool::Fill, "Fill", QKeySequence(Qt::CTRL | Qt::Key_F));
    row->addStretch();
    mapMirrorXButton = addButton(row, "Mirror X", [this] { transformMap(Transform::MirrorX); });
    mapMirrorYButton = addButton(row, "Mirror Y", [this] { transformMap(Transform::MirrorY); });
    mapRotateButton = addButton(row, "Rotate", [this] {
        transformMap(mapRotateButton->isChecked() ? Transform::Clockwise : Transform::Counterclockwise);
    });
    for (auto *button : {mapMirrorXButton, mapMirrorYButton, mapRotateButton}) {
        button->setCheckable(true);
        button->setStyleSheet("QPushButton:checked { background-color: palette(highlight);"
                              " color: palette(highlighted-text); }");
        button->setToolTip("Transform the brush, or right-click or right-drag to select placed tiles");
    }
    auto *gridButton = new QPushButton("Grid");
    gridButton->setCheckable(true);
    gridButton->setChecked(true);
    row->addWidget(gridButton);
    connect(gridButton, &QPushButton::toggled, this, [this](bool visible) {
        mapCanvas->setGridVisible(visible);
    });
    shortcut(addButton(row, "Zoom In", [this] { mapCanvas->zoom(1); }), QKeySequence(Qt::Key_Equal));
    shortcut(addButton(row, "Zoom Out", [this] { mapCanvas->zoom(-1); }), QKeySequence(Qt::Key_Minus));
    layout->addWidget(mapToolbar);
}

void EditorWindow::setMapTool(MapTool tool) {
    mapTool = tool;
    mapCanvas->rectanglePreview = {};
    mapDragStart.reset();
    lastMapStroke.reset();
    const std::array<QString, 5> labels{
        "Pencil", "Rectangle", "Fill", "Drag an area to copy", "Click a cell to paste"
    };
    const int index = static_cast<int>(tool);
    if (index < int(mapToolButtons.size())) {
        mapToolButtons[index]->setChecked(true);
    } else {
        auto *group = mapToolButtons[0]->group();
        group->setExclusive(false);
        if (auto *checked = group->checkedButton())
            checked->setChecked(false);
        group->setExclusive(true);
    }
    toolStatus->setText("Tool: " + labels[index]);
    updateMap();
}

TileGroup EditorWindow::mapBrush() const {
    TileGroup brush{{QPoint(), TilePlacement{mapBrushTile}}};
    if (mapBrushGroup >= 0 && mapBrushGroup < project().groups.size())
        brush = project().groups[mapBrushGroup].tiles;
    const auto apply = [&brush](Transform operation) {
        const QSize size = groupSize(brush);
        TileGroup result;
        for (auto tile = brush.cbegin(); tile != brush.cend(); ++tile) {
            auto placement = tile.value();
            transformPlacement(placement, operation);
            result.insert(transformed(tile.key(), size, operation), placement);
        }
        brush = std::move(result);
    };
    if (mapBrushTransform.mirrored)
        apply(Transform::MirrorX);
    for (int turn = 0; turn < mapBrushTransform.quarterTurns; ++turn)
        apply(Transform::Clockwise);
    for (auto &placement : brush) {
        if (mapBrushTransform.rotated)
            placement.rotated = !placement.rotated;
        if (useMiniPalettes)
            placement.miniPalette = project().tiles[placement.id].miniPalette;
    }
    return brush;
}

void EditorWindow::editMap(QPoint point, QEvent::Type type, Qt::MouseButton button) {
    if (button != Qt::LeftButton && button != Qt::RightButton)
        return;
    const QRect bounds = mapCanvas->bounds();
    if (type == QEvent::MouseButtonPress && !bounds.contains(point))
        return;
    point = {qBound(bounds.left(), point.x(), bounds.right()),
             qBound(bounds.top(), point.y(), bounds.bottom())};
    const bool selecting = button == Qt::RightButton || mapTool == MapTool::Select;
    const bool dragging = selecting || mapTool == MapTool::Rectangle;
    if (dragging) {
        if (type == QEvent::MouseButtonPress)
            mapDragStart = point;
        if (!mapDragStart)
            return;
        const QPoint start = *mapDragStart;
        const QRect area(QPoint(qMin(start.x(), point.x()), qMin(start.y(), point.y())),
                         QPoint(qMax(start.x(), point.x()), qMax(start.y(), point.y())));
        if (selecting) {
            mapCanvas->selection = area;
        } else {
            mapCanvas->selection = {};
            mapCanvas->rectanglePreview = area;
        }
        if (type == QEvent::MouseButtonRelease) {
            mapDragStart.reset();
            if (!selecting) {
                paintMap(area, mapBrush());
                mapCanvas->rectanglePreview = {};
            } else if (mapTool == MapTool::Select) {
                copyMap();
                setMapTool(MapTool::Pencil);
            }
        }
    } else if (mapTool == MapTool::Pencil) {
        if (type == QEvent::MouseButtonPress) {
            mapCanvas->selection = {};
            lastMapStroke = point;
        }
        if (!lastMapStroke)
            return;
        const TileGroup brush = mapBrush();
        const QSize size = groupSize(brush);
        const QPoint start = *lastMapStroke;
        const QPoint delta = point - start;
        const int steps = qMax(qAbs(delta.x()), qAbs(delta.y()));
        for (int step = 0; step <= steps; ++step) {
            const QPoint offset = steps ? (QPointF(delta) * (qreal(step) / steps)).toPoint() : QPoint();
            const QPoint anchor = start + offset;
            const QSize available(bounds.width() - anchor.x(), bounds.height() - anchor.y());
            paintMap(QRect(anchor, size.boundedTo(available)), brush);
        }
        lastMapStroke = point;
        if (type == QEvent::MouseButtonRelease)
            lastMapStroke.reset();
    } else if (type == QEvent::MouseButtonPress) {
        mapCanvas->selection = {};
        if (mapTool == MapTool::Fill)
            fillMap(point, mapBrush());
        else
            pasteMap(point);
    }
    updateMap();
}

void EditorWindow::paintMap(QRect area, const TileGroup &brush) {
    const QSize size = groupSize(brush);
    const QRect clipped = area.intersected(mapCanvas->bounds());
    auto &map = project().map;
    for (qint64 y = area.top(); y <= clipped.bottom(); y += size.height()) {
        for (qint64 x = area.left(); x <= clipped.right(); x += size.width()) {
            for (auto tile = brush.cbegin(); tile != brush.cend(); ++tile) {
                const qint64 column = x + tile.key().x();
                const qint64 row = y + tile.key().y();
                if (column <= clipped.right() && row <= clipped.bottom())
                    map.insert({int(column), int(row)}, tile.value());
            }
        }
    }
}

void EditorWindow::fillMap(QPoint start, const TileGroup &brush) {
    auto &map = project().map;
    const TilePlacement target = map.value(start);
    const auto matches = [&target](const TilePlacement &tile) {
        return tile.id == target.id && tile.quarterTurns == target.quarterTurns &&
               tile.mirrored == target.mirrored && tile.miniPalette == target.miniPalette;
    };
    const QSize size = groupSize(brush);
    if (size == QSize(1, 1) && matches(brush.first()))
        return;

    const QRect bounds = mapCanvas->bounds();
    QSet<QPoint> visited{start};
    QList<QPoint> pending{start};
    while (!pending.isEmpty()) {
        const QPoint point = pending.takeLast();
        for (QPoint direction : adjacent) {
            const QPoint next = point + direction;
            if (bounds.contains(next) && !visited.contains(next) && matches(map.value(next))) {
                visited.insert(next);
                pending.append(next);
            }
        }
        const QPoint offset = point - start;
        const QPoint pattern((offset.x() % size.width() + size.width()) % size.width(),
                             (offset.y() % size.height() + size.height()) % size.height());
        const auto tile = brush.constFind(pattern);
        if (tile != brush.cend())
            map.insert(point, tile.value());
    }
}

void EditorWindow::copyMap() {
    const QRect selection = mapCanvas->selection;
    if (selection.isEmpty()) {
        setMapTool(MapTool::Select);
        return;
    }
    auto &data = project();
    data.clipboardSize = selection.size();
    data.mapClipboard.clear();
    for (auto tile = data.map.cbegin(); tile != data.map.cend(); ++tile) {
        if (selection.contains(tile.key()))
            data.mapClipboard.insert(tile.key() - selection.topLeft(), tile.value());
    }
    updateMap();
}

void EditorWindow::pasteMap(QPoint point) {
    auto &data = project();
    const QRect bounds = mapCanvas->bounds();
    const QSize size(qMin(data.clipboardSize.width(), bounds.width() - point.x()),
                     qMin(data.clipboardSize.height(), bounds.height() - point.y()));
    const QRect destination(point, size);
    for (auto tile = data.map.begin(); tile != data.map.end();) {
        if (destination.contains(tile.key()))
            tile = data.map.erase(tile);
        else
            ++tile;
    }
    for (auto tile = data.mapClipboard.cbegin(); tile != data.mapClipboard.cend(); ++tile) {
        if (tile.key().x() < size.width() && tile.key().y() < size.height())
            data.map.insert(point + tile.key(), tile.value());
    }
    setMapTool(MapTool::Pencil);
}

void EditorWindow::transformMap(Transform operation) {
    const bool rotates = operation == Transform::Clockwise || operation == Transform::Counterclockwise;
    const bool checked = operation == Transform::Clockwise;
    if (mapCanvas->selection.isEmpty()) {
        transformPlacement(mapBrushTransform, operation);
        if (rotates)
            mapBrushTransform.rotated = checked;
        updateMap();
        return;
    }
    auto &map = project().map;
    for (auto tile = map.begin(); tile != map.end(); ++tile) {
        if (!mapCanvas->selection.contains(tile.key()))
            continue;
        if (rotates) {
            if (tile->rotated == checked)
                continue;
            tile->rotated = checked;
        }
        transformPlacement(tile.value(), operation);
    }
    updateMap();
}

void EditorWindow::updateMap() {
    const auto &data = project();
    mapPasteButton->setEnabled(!data.clipboardSize.isEmpty());
    bool hasTiles = false;
    bool allRotated = true;
    bool allMirroredX = true;
    bool allMirroredY = true;
    if (!mapCanvas->selection.isEmpty()) {
        for (auto tile = data.map.cbegin(); tile != data.map.cend(); ++tile) {
            if (mapCanvas->selection.contains(tile.key())) {
                hasTiles = true;
                allRotated = allRotated && tile->rotated;
                allMirroredX = allMirroredX && tile->mirroredOnAxis(true);
                allMirroredY = allMirroredY && tile->mirroredOnAxis(false);
                if (!allRotated && !allMirroredX && !allMirroredY)
                    break;
            }
        }
    }
    const bool editingBrush = mapCanvas->selection.isEmpty() &&
        mapTool != MapTool::Select && mapTool != MapTool::Paste;
    for (auto *button : {mapMirrorXButton, mapMirrorYButton, mapRotateButton})
        button->setEnabled(hasTiles || editingBrush);
    mapMirrorXButton->setChecked(editingBrush ? mapBrushTransform.mirroredOnAxis(true) : hasTiles && allMirroredX);
    mapMirrorYButton->setChecked(editingBrush ? mapBrushTransform.mirroredOnAxis(false) : hasTiles && allMirroredY);
    mapRotateButton->setChecked(editingBrush ? mapBrushTransform.rotated : hasTiles && allRotated);
    mapCanvas->viewport()->update();
}
