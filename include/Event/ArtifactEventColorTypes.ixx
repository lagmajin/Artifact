module;
#include <QString>

export module Artifact.Event.Color.Types;


export namespace Artifact {

struct FontChangedEvent {
    QString fontName;
};

struct ColorSwatchSelectedEvent {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;
};

struct ColorSwatchChangedEvent {
};

enum class ColorScienceManagerChangeKind {
    SettingsChanged,
    LutChanged,
    CompositionSettingsChanged
};

struct ColorScienceManagerChangedEvent {
    ColorScienceManagerChangeKind kind =
        ColorScienceManagerChangeKind::SettingsChanged;
    QString compositionId;
};

enum class OCIOManagerChangeKind {
    ConfigChanged,
    WorkingSpaceChanged,
    DisplayViewChanged
};

struct OCIOManagerChangedEvent {
    OCIOManagerChangeKind kind = OCIOManagerChangeKind::ConfigChanged;
    QString colorSpace;
    QString display;
    QString view;
};

} // namespace Artifact
