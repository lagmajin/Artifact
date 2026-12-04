module;

#include "../../../ArtifactCore/include/Define/DllExportMacro.hpp"
#include <QString>
#include <QColor>
#include <QList>
#include <QMap>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>
#include <wobjectimpl.h>
export module Artifact.Color.Palette;

import Color.Float;





export namespace ArtifactCore::Color {

struct NamedColor {
    QString name;
    ArtifactCore::FloatColor color;
};

class ColorPalette {
public:
    int schemaVersion = 1;
    QString name;
    QList<NamedColor> colors;

    QJsonObject toJson() const;
    static ColorPalette fromJson(const QJsonObject& json);
};

class LIBRARY_DLL_API ColorPaletteManager {
private:
    QMap<QString, ColorPalette> palettes_;
    QString lastError_;

public:
    bool addPalette(const ColorPalette& palette);
    bool removePalette(const QString& name);
    ColorPalette* getPalette(const QString& name);
    QStringList paletteNames() const;

    bool loadFromFile(const QString& filePath);
    bool saveToFile(const QString& filePath) const;

    QString lastError() const { return lastError_; }
    void setLastError(const QString& error) { lastError_ = error; }
};

} // namespace ArtifactCore::Color

namespace Artifact {
using ArtifactCore::Color::NamedColor;
using ArtifactCore::Color::ColorPalette;
using ArtifactCore::Color::ColorPaletteManager;
}

W_REGISTER_ARGTYPE(Artifact::ColorPalette)
