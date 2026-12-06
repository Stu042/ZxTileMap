#include "editorwindow.h"
#include "mapcanvas.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTextStream>
#include <limits>

namespace {
constexpr int maxDataLineLength = 256;
// An even byte count keeps palette pairs and 512-mode map entries together.
constexpr int bytesPerLine = 50;

void writeMetadata(QTextStream &out, const QString &prefix, const QJsonObject &object) {
    const QString json = QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
    qsizetype start = 0;
    while (start < json.size()) {
        qsizetype length = qMin(maxDataLineLength - prefix.size(), json.size() - start);
        if (json[start + length - 1].isHighSurrogate())
            --length;
        out << prefix << json.mid(start, length) << '\n';
        start += length;
    }
}

QString hexByte(int value) {
    return '$' + QString("%1").arg(value, 2, 16, QLatin1Char('0')).toUpper();
}

void writeBytes(QTextStream &out, const QString &prefix, const QList<int> &bytes) {
    for (qsizetype i = 0; i < bytes.size(); ++i)
        out << (i == 0 ? prefix + "db " : ", ") << hexByte(bytes[i]);
    out << '\n';
}

bool readBytes(const QString &line, QList<int> &bytes) {
    bytes.clear();
    if (!line.startsWith("db "))
        return false;
    for (QString value : line.mid(3).split(',')) {
        value = value.trimmed();
        int base = 10;
        if (value.startsWith('$') || value.startsWith("0x", Qt::CaseInsensitive)) {
            base = 16;
            value.remove(0, value.startsWith('$') ? 1 : 2);
        }
        bool valid = false;
        const int number = value.toInt(&valid, base);
        if (!valid || number < 0 || number > 255)
            return false;
        bytes.append(number);
    }
    return !bytes.isEmpty();
}

int mapAttribute(const TilePlacement &tile, int mini) {
    const bool rotate = tile.quarterTurns % 2;
    const bool mirrorX = tile.mirroredOnAxis(true);
    const bool mirrorY = tile.mirroredOnAxis(false);
    return (mini << 4) | (mirrorX << 3) | (mirrorY << 2) |
           (rotate << 1) | (tile.id >> 8);
}

TilePlacement mapPlacement(int index, int attribute) {
    const bool mirrorX = attribute & 8;
    const bool mirrorY = attribute & 4;
    const bool rotate = attribute & 2;
    const bool flipBoth = rotate ? mirrorX : mirrorY;
    return {index | ((attribute & 1) << 8), 2 * flipBoth + rotate,
            mirrorX != mirrorY, rotate, attribute >> 4};
}

QJsonArray encodePlacements(const TileGroup &tiles) {
    QJsonArray placements;
    for (auto it = tiles.cbegin(); it != tiles.cend(); ++it) {
        const auto &tile = it.value();
        placements.append(QJsonArray{it.key().x(), it.key().y(), tile.id, tile.quarterTurns,
                                     tile.mirrored, tile.rotated, tile.miniPalette});
    }
    return placements;
}

bool decodePlacements(const QJsonValue &value, int count, TileGroup &tiles) {
    if (!value.isArray())
        return false;
    for (const auto item : value.toArray()) {
        const auto fields = item.toArray();
        if (fields.size() != 7)
            return false;
        const int x = fields[0].toInt(-1);
        const int y = fields[1].toInt(-1);
        const int id = fields[2].toInt(-1);
        const int turns = fields[3].toInt(-1);
        const int mini = fields[6].toInt(-2);
        const QPoint point(x, y);
        if (x < 0 || y < 0 || x == std::numeric_limits<int>::max() ||
            y == std::numeric_limits<int>::max() || id < 0 || id >= count ||
            turns < 0 || turns > 3 || !fields[4].isBool() || !fields[5].isBool() ||
            mini < -1 || mini > 15 || tiles.contains(point))
            return false;
        tiles.insert(point, {id, turns, fields[4].toBool(), fields[5].toBool(), mini});
    }
    return true;
}
}

void EditorWindow::saveProject() {
    const QString path = QFileDialog::getSaveFileName(this, "Save Project", "project.asm",
                                                     "Assembly files (*.asm)");
    if (path.isEmpty())
        return;
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&file);
        writeProject(out);
        out.flush();
        if (out.status() == QTextStream::Ok && file.commit()) {
            statusBar()->showMessage("Project saved", 4000);
            return;
        }
    }
    QMessageBox::warning(this, "Save Project", file.errorString());
}

void EditorWindow::loadProject() {
    const QString path = QFileDialog::getOpenFileName(this, "Load Project", {},
                                                     "Assembly files (*.asm)");
    if (path.isEmpty())
        return;
    QFile file(path);
    QString error;
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream input(&file);
        if (readProject(input, error)) {
            statusBar()->showMessage("Project loaded", 4000);
            return;
        }
    } else {
        error = file.errorString();
    }
    QMessageBox::warning(this, "Load Project", error);
}

void EditorWindow::writeProject(QTextStream &out) const {
    QJsonArray names;
    QStringList symbols;
    const QRegularExpression identifier("^[A-Za-z_][A-Za-z_0-9]*$");
    const QRegularExpression tileLabel("^Tile[0-9]+$", QRegularExpression::CaseInsensitiveOption);
    QSet<QString> used{"palette", "tilemap", "tileflags"};
    for (auto *name : flagNames) {
        const QString original = name->text();
        QString symbol = original;
        if (symbol.size() > maxDataLineLength - 7 || !identifier.match(symbol).hasMatch() || tileLabel.match(symbol).hasMatch() ||
            used.contains(symbol.toLower())) {
            symbol = QString("ZxFlag%1").arg(symbols.size());
            while (used.contains(symbol.toLower()))
                symbol += '_';
        }
        names.append(symbol == original ? QJsonValue() : QJsonValue(original));
        used.insert(symbol.toLower());
        symbols.append(symbol);
    }

    out << "Palette:\n";
    QList<int> bytes;
    for (const auto colour : paletteEntries) {
        bytes.append(colour & 255);
        bytes.append(colour >> 8);
        if (bytes.size() == bytesPerLine) {
            writeBytes(out, {}, bytes);
            bytes.clear();
        }
    }

    if (!bytes.isEmpty())
        writeBytes(out, {}, bytes);

    const auto dimensions = mapCanvas->bounds().size();
    const auto writeMode = [&](int mode) {
        const auto &data = projects[mode];
        const int count = mode ? 512 : 256;
        for (int id = 0; id < count; ++id) {
            out << "Tile" << id << ":\n";
            const auto &tile = data.tiles[id];
            for (const auto &row : tile.pixels) {
                bytes.clear();
                for (int x = 0; x < tileSize; x += mode ? 2 : 1)
                    bytes.append(mode ? (row[x] << 4) | row[x + 1] : row[x]);
                writeBytes(out, {}, bytes);
            }
        }
        out << "TileMap:\n";
        for (int y = 0; y < dimensions.height(); ++y) {
            bytes.clear();
            for (int x = 0; x < dimensions.width(); ++x) {
                const auto it = data.map.constFind({x, y});
                const TilePlacement tile = it == data.map.cend() ? TilePlacement{0} : it.value();
                if (mode) {
                    const int mini = it == data.map.cend() ? 0 :
                        (tile.miniPalette < 0 ? data.tiles[tile.id].miniPalette : tile.miniPalette);
                    bytes.append(mapAttribute(tile, mini));
                }
                bytes.append(tile.id & 255);
                if (bytes.size() == bytesPerLine) {
                    writeBytes(out, {}, bytes);
                    bytes.clear();
                }
            }
            if (!bytes.isEmpty())
                writeBytes(out, {}, bytes);
        }

    };
    writeMode(useMiniPalettes);
    for (int bit = 0; bit < 8; ++bit)
        out << symbols[bit] << ": equ " << bit << '\n';
    out << "TileFlags:\n";
    bytes.clear();
    for (int id = 0; id < (useMiniPalettes ? 512 : 256); ++id) {
        int mask = 0;
        for (int bit = 0; bit < 8; ++bit)
            mask |= int(tileFlags[id][bit]) << bit;
        bytes.append(mask);
        if (bytes.size() == bytesPerLine) {
            writeBytes(out, {}, bytes);
            bytes.clear();
        }
    }
    if (!bytes.isEmpty())
        writeBytes(out, {}, bytes);
    for (int mode = 0; mode < 2; ++mode) {
        const auto &data = projects[mode];
        const bool active = mode == useMiniPalettes;
        QJsonObject state;
        QJsonObject artwork;
        QJsonObject palettes;
        for (int id = 0; id < (mode ? 512 : 256); ++id) {
            const auto &tile = data.tiles[id];
            if (tile.miniPalette)
                palettes.insert(QString::number(id), tile.miniPalette);
            if (active)
                continue;
            QByteArray pixels;
            bool painted = false;
            for (const auto &row : tile.pixels) {
                for (int pixel : row) {
                    pixels.append(char(pixel));
                    painted |= pixel != 0;
                }
            }
            if (painted)
                artwork.insert(QString::number(id), QString::fromLatin1(pixels.toHex()));
        }
        if (!artwork.isEmpty())
            state.insert("artwork", artwork);
        if (!palettes.isEmpty())
            state.insert("palettes", palettes);
        if (!data.groups.isEmpty()) {
            QJsonArray groups;
            for (const auto &group : data.groups)
                groups.append(QJsonObject{{"rotated", group.rotated}, {"tiles", encodePlacements(group.tiles)}});
            state.insert("groups", groups);
        }
        TileGroup extras;
        const QRect bounds(QPoint{}, dimensions);
        for (auto it = data.map.cbegin(); it != data.map.cend(); ++it) {
            const auto &tile = it.value();
            if (!active || !bounds.contains(it.key())) {
                extras.insert(it.key(), tile);
            } else if (mode) {
                const int mini = tile.miniPalette < 0 ? data.tiles[tile.id].miniPalette : tile.miniPalette;
                const int attribute = mapAttribute(tile, mini);
                if ((tile.id == 0 && attribute == 0) || tile.rotated != bool(attribute & 2))
                    extras.insert(it.key(), {0, 0, false, tile.rotated});
            } else if (tile.id == 0 || tile.quarterTurns || tile.mirrored || tile.rotated) {
                extras.insert(it.key(), {0, tile.quarterTurns, tile.mirrored, tile.rotated});
            }
        }
        if (!extras.isEmpty())
            state.insert("map", encodePlacements(extras));
        if (!state.isEmpty())
            writeMetadata(out, QString("; Mode%1 ").arg(mode), state);
    }

    QJsonObject upperFlags;
    if (!useMiniPalettes) {
        for (int id = 256; id < 512; ++id) {
            int mask = 0;
            for (int bit = 0; bit < 8; ++bit)
                mask |= int(tileFlags[id][bit]) << bit;
            if (mask)
                upperFlags.insert(QString::number(id), mask);
        }
    }
    const QJsonObject header{{"sparse", true}, {"mode", int(useMiniPalettes)}, {"width", dimensions.width()},
                             {"height", dimensions.height()}, {"flagNames", names},
                             {"upperFlags", upperFlags}, {"transparentIndex", transparentIndex->value()}};
    writeMetadata(out, "; ZxTileMap ", header);
}

bool EditorWindow::readProject(QTextStream &input, QString &error) {
    QStringList assembly;
    QStringList inactive;
    QString headerJson;
    std::array<QString, 2> stateJson;
    error = "The file contains incomplete or invalid project data.";
    while (!input.atEnd()) {
        const QString line = input.readLine();
        if (line.startsWith(";| ")) {
            inactive.append(line.mid(3).trimmed());
        } else if (line.startsWith("; ZxTileMap ")) {
            headerJson += line.mid(12);
        } else if (line.startsWith("; Mode0 ") || line.startsWith("; Mode1 ")) {
            stateJson[line[6].digitValue()] += line.mid(8);
        } else {
            const QString data = line.section(';', 0, 0).trimmed();
            if (!data.isEmpty())
                assembly.append(data);
        }
    }
    if (input.status() != QTextStream::Ok)
        return false;

    const auto header = QJsonDocument::fromJson(headerJson.toUtf8()).object();
    if (!headerJson.isEmpty() && header.isEmpty())
        return false;
    std::array<QJsonObject, 2> states;
    for (int index = 0; index < 2; ++index) {
        states[index] = QJsonDocument::fromJson(stateJson[index].toUtf8()).object();
        if (!stateJson[index].isEmpty() && states[index].isEmpty())
            return false;
    }

    qsizetype cursor = 0;
    const auto consume = [](const QStringList &lines, qsizetype &next, const QString &expected) {
        return next < lines.size() && lines[next++] == expected;
    };
    std::array<quint16, 256> loadedPalette{};
    QList<int> bytes;
    if (!consume(assembly, cursor, "Palette:"))
        return false;
    int colours = 0;
    while (cursor < assembly.size() && assembly[cursor].startsWith("db ")) {
        if (!readBytes(assembly[cursor++], bytes) || bytes.size() > 64 || bytes.size() % 2 ||
            colours + bytes.size() / 2 > 256)
            return false;
        for (qsizetype i = 0; i < bytes.size(); i += 2) {
            if (bytes[i + 1] > 1)
                return false;
            loadedPalette[colours++] = bytes[i] | (bytes[i + 1] << 8);
        }
    }
    if (colours != 256 || cursor >= assembly.size())
        return false;

    const int mode = header.isEmpty() ? int(assembly.contains("Tile511:")) : header["mode"].toInt(-1);
    if (mode < 0 || mode > 1)
        return false;
    int width = header["width"].toInt();
    int height = header["height"].toInt();
    if (!header.isEmpty() && (width < mapWidth->minimum() || height < mapHeight->minimum()))
        return false;

    const bool sparse = header["sparse"].toBool();
    std::array<Project, 2> loadedProjects{};
    const auto readState = [&](int index) {
        const auto &state = states[index];
        auto &data = loadedProjects[index];
        const int count = index ? 512 : 256;
        if (state.contains("map") && !decodePlacements(state["map"], count, data.map))
            return false;
        if (state.contains("groups") && !state["groups"].isArray())
            return false;
        for (const auto item : state["groups"].toArray()) {
            const auto group = item.toObject();
            SavedGroup saved;
            if (!group["rotated"].isBool() ||
                !decodePlacements(group["tiles"], count, saved.tiles) || saved.tiles.size() < 2)
                return false;
            saved.rotated = group["rotated"].toBool();
            data.groups.append(std::move(saved));
        }
        const auto palettes = state["palettes"].toObject();
        for (auto it = palettes.constBegin(); it != palettes.constEnd(); ++it) {
            bool valid = false;
            const int id = it.key().toInt(&valid);
            const int mini = (*it).toInt(-1);
            if (!valid || id < 0 || id >= count || mini < 0 || mini > 15)
                return false;
            data.tiles[id].miniPalette = mini;
        }
        const auto artwork = state["artwork"].toObject();
        for (auto it = artwork.constBegin(); it != artwork.constEnd(); ++it) {
            bool valid = false;
            const int id = it.key().toInt(&valid);
            const auto hex = (*it).toString().toLatin1();
            const auto pixels = QByteArray::fromHex(hex);
            if (index == mode || !valid || id < 0 || id >= count ||
                pixels.size() != tileSize * tileSize || pixels.toHex() != hex)
                return false;
            qsizetype offset = 0;
            for (auto &row : data.tiles[id].pixels) {
                for (int &pixel : row) {
                    pixel = quint8(pixels[offset++]);
                    if (index && pixel > 15)
                        return false;
                }
            }
        }
        return true;
    };
    if (!readState(0) || !readState(1))
        return false;
    const auto readMode = [&](int index, const QStringList &lines, qsizetype &next) {
        auto &data = loadedProjects[index];
        const auto &state = states[index];
        const int count = index ? 512 : 256;
        const auto minis = state["miniPalettes"].toArray();
        if (!sparse && !state.isEmpty() && minis.size() != count)
            return false;
        for (int id = 0; id < count; ++id) {
            if (!consume(lines, next, QString("Tile%1:").arg(id)))
                return false;
            auto &tile = data.tiles[id];
            if (!sparse && !state.isEmpty()) {
                tile.miniPalette = minis[id].toInt(-1);
                if (tile.miniPalette < 0 || tile.miniPalette > 15)
                    return false;
            }
            for (auto &row : tile.pixels) {
                if (next >= lines.size() || !readBytes(lines[next++], bytes) ||
                    bytes.size() != (index ? tileSize / 2 : tileSize))
                    return false;
                for (int x = 0; x < tileSize; ++x)
                    row[x] = index ? (bytes[x / 2] >> (x % 2 ? 0 : 4)) & 15 : bytes[x];
            }
        }
        if (!consume(lines, next, "TileMap:"))
            return false;
        int x = 0;
        int y = 0;
        const int stride = index ? 2 : 1;
        while (next < lines.size() && lines[next].startsWith("db ")) {
            if (!readBytes(lines[next++], bytes) || bytes.size() % stride ||
                bytes.size() / stride > std::numeric_limits<int>::max() || (height && y >= height))
                return false;
            if (width == 0)
                width = int(bytes.size() / stride);
            if (bytes.size() / stride > width - x)
                return false;
            for (qsizetype byte = 0; byte < bytes.size(); byte += stride, ++x) {
                const QPoint point(x, y);
                auto it = data.map.find(point);
                const int id = bytes[byte + stride - 1];
                const int attribute = index ? bytes[byte] : 0;
                if (it == data.map.end() && (sparse || !state.isEmpty()) && id == 0 && attribute == 0)
                    continue;
                const auto original = it == data.map.end() ? TilePlacement{} : it.value();
                auto placement = index ? mapPlacement(id, attribute) : original;
                if (!index)
                    placement.id = id;
                if (index && original.id >= 0)
                    placement.rotated = original.rotated;
                if (it == data.map.end())
                    data.map.insert(point, placement);
                else
                    it.value() = placement;
            }
            if (x == width) {
                x = 0;
                ++y;
            }
        }
        if (height == 0)
            height = y;
        return x == 0 && y > 0 && y == height;
    };

    if (!readMode(mode, assembly, cursor))
        return false;
    if (!inactive.isEmpty()) {
        qsizetype other = 0;
        if (!readMode(!mode, inactive, other) || other != inactive.size())
            return false;
    }

    std::array<QString, 8> names;
    const QRegularExpression equ("^(.+):\\s*equ\\s+([0-7])$", QRegularExpression::CaseInsensitiveOption);
    QSet<int> defined;
    while (cursor < assembly.size() && assembly[cursor] != "TileFlags:") {
        const auto match = equ.match(assembly[cursor++]);
        if (!match.hasMatch())
            return false;
        const int bit = match.captured(2).toInt();
        if (defined.contains(bit))
            return false;
        defined.insert(bit);
        names[bit] = match.captured(1);
    }
    if (!consume(assembly, cursor, "TileFlags:"))
        return false;
    const auto originalNames = header["flagNames"].toArray();
    for (int bit = 0; bit < 8; ++bit) {
        if (!defined.contains(bit))
            names[bit] = QString("Flag %1").arg(bit + 1);
        if (originalNames.size() == 8 && originalNames[bit].isString())
            names[bit] = originalNames[bit].toString();
    }

    std::array<std::array<bool, 8>, 512> loadedFlags{};
    const auto setFlags = [&](int id, int mask) {
        for (int bit = 0; bit < 8; ++bit)
            loadedFlags[id][bit] = mask & (1 << bit);
    };
    const int count = mode ? 512 : 256;
    int id = 0;
    while (cursor < assembly.size()) {
        if (!readBytes(assembly[cursor++], bytes) || bytes.size() > 64 || id + bytes.size() > count)
            return false;
        for (int mask : bytes)
            setFlags(id++, mask);
    }
    if (id != count)
        return false;
    const auto upperFlags = header["upperFlags"].toArray();
    if (!mode && !upperFlags.isEmpty()) {
        if (upperFlags.size() != 256)
            return false;
        for (const auto flag : upperFlags) {
            const int mask = flag.toInt(-1);
            if (mask < 0 || mask > 255)
                return false;
            setFlags(id++, mask);
        }
    }

    if (!mode && sparse) {
        const auto flags = header["upperFlags"].toObject();
        for (auto it = flags.constBegin(); it != flags.constEnd(); ++it) {
            bool valid = false;
            const int tile = it.key().toInt(&valid);
            const int mask = (*it).toInt(-1);
            if (!valid || tile < 256 || tile >= 512 || mask < 0 || mask > 255)
                return false;
            setFlags(tile, mask);
        }
    }

    projects = std::move(loadedProjects);
    paletteEntries = loadedPalette;
    tileFlags = loadedFlags;
    for (int bit = 0; bit < 8; ++bit)
        flagNames[bit]->setText(names[bit]);
    tileMode->setCurrentIndex(mode);
    mapWidth->setValue(width);
    mapHeight->setValue(height);
    transparentIndex->setValue(header["transparentIndex"].toInt());
    mapCanvas->selection = {};
    editedGroup = -1;
    focusedTile = -1;
    editedColourIndex = -1;
    copiedColour.reset();
    populateTiles();
    refreshGroups();
    selectTile(tiles->currentRow(), true);
    setMapTool(MapTool::Pencil);
    showPalette();
    showEditor(activeEditor);
    updateMap();
    return true;
}
