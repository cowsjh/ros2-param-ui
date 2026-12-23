#pragma once
#include <QStringList>

#include "param.hpp"

// What the user set for the display of a parameter, kept by node and name: favourite, slider range, choices.
void loadPreferences(const QString & node, Param & param);  // also guesses a range where there is none
void savePreferences(const QString & node, const Param & param);

struct PresetValue {
  QString node, param;
  Param::Type type;
  QVariant value;
};
QStringList presetNames(const QString & repo);
std::vector<PresetValue> loadPreset(const QString & repo, const QString & name);
void savePreset(const QString & repo, const QString & name, const std::vector<PresetValue> & values);
void deletePreset(const QString & repo, const QString & name);
