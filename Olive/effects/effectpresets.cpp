/***

    Olive - Non-Linear Video Editor
    Copyright (C) 2019  Olive Team

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.

***/

#include "effectpresets.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <algorithm>

#include "effects/effect.h"
#include "global/path.h"

namespace {

QString preset_dir() {
  return get_data_dir().filePath(QStringLiteral("presets"));
}

QString sanitize_filename(const QString& input) {
  QString out;
  const QString forbidden = QStringLiteral("<>:\"/\\|?*");
  for (int i = 0; i < input.size(); i++) {
    const QChar c = input.at(i);
    if (c.unicode() < 32 || forbidden.contains(c)) {
      out.append('_');
    } else {
      out.append(c);
    }
  }
  out = out.trimmed();
  while (out.endsWith('.')) out.chop(1);
  if (out.isEmpty()) out = QStringLiteral("Preset");
  if (out.size() > 80) out = out.left(80).trimmed();
  return out;
}

QString preset_file_path(const EffectMeta* meta, const QString& name) {
  const QString file_name = sanitize_filename(olive::EffectPresets::PresetEffectKey(meta))
      + QStringLiteral("__") + sanitize_filename(name) + QStringLiteral(".xml");
  return QDir(preset_dir()).filePath(file_name);
}

}

namespace olive {
namespace EffectPresets {

QString PresetEffectKey(const EffectMeta* meta) {
  if (meta == nullptr) return QString();
  return meta->category + QStringLiteral("/") + meta->name;
}

QVector<EffectPreset> List(const EffectMeta* meta) {
  QVector<EffectPreset> result;
  if (meta == nullptr) return result;

  const QString key = PresetEffectKey(meta);
  QDir dir(preset_dir());
  if (!dir.exists()) return result;

  const QStringList files = dir.entryList(QStringList(QStringLiteral("*.xml")), QDir::Files, QDir::Name);
  for (int i = 0; i < files.size(); i++) {
    QFile file(dir.filePath(files.at(i)));
    if (!file.open(QIODevice::ReadOnly)) continue;

    QXmlStreamReader reader(&file);
    while (!reader.atEnd() && !reader.hasError()) {
      reader.readNext();
      if (reader.isStartElement() && reader.name() == QLatin1String("preset")) {
        const QXmlStreamAttributes attrs = reader.attributes();
        const QString effect_attr = attrs.value(QStringLiteral("effect")).toString();
        const QString name_attr = attrs.value(QStringLiteral("name")).toString();
        const QByteArray encoded = attrs.value(QStringLiteral("data")).toLatin1();
        if (effect_attr == key && !name_attr.isEmpty() && !encoded.isEmpty()) {
          EffectPreset preset;
          preset.name = name_attr;
          preset.data = QByteArray::fromBase64(encoded);
          if (!preset.data.isEmpty()) result.append(preset);
        }
        break;
      }
    }
    file.close();
  }

  std::sort(result.begin(), result.end(), [](const EffectPreset& a, const EffectPreset& b) {
    return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
  });
  return result;
}

bool Exists(const EffectMeta* meta, const QString& name) {
  const QVector<EffectPreset> presets = List(meta);
  for (int i = 0; i < presets.size(); i++) {
    if (presets.at(i).name.compare(name, Qt::CaseInsensitive) == 0) return true;
  }
  return false;
}

bool Save(Effect* effect, const QString& name, QString* error) {
  if (effect == nullptr || effect->meta == nullptr) {
    if (error) *error = QStringLiteral("No effect is selected.");
    return false;
  }
  const QString trimmed = name.trimmed();
  if (trimmed.isEmpty()) {
    if (error) *error = QStringLiteral("Enter a preset name.");
    return false;
  }

  QDir dir;
  if (!dir.mkpath(preset_dir())) {
    if (error) *error = QCoreApplication::translate("EffectPresets", "Could not create the preset folder:\n%1").arg(preset_dir());
    return false;
  }

  QFile file(preset_file_path(effect->meta, trimmed));
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    if (error) *error = QCoreApplication::translate("EffectPresets", "Could not open the preset file for writing:\n%1").arg(file.fileName());
    return false;
  }

  QXmlStreamWriter writer(&file);
  writer.setAutoFormatting(true);
  writer.writeStartDocument();
  writer.writeStartElement(QStringLiteral("preset"));
  writer.writeAttribute(QStringLiteral("version"), QStringLiteral("1"));
  writer.writeAttribute(QStringLiteral("name"), trimmed);
  writer.writeAttribute(QStringLiteral("effect"), PresetEffectKey(effect->meta));
  writer.writeAttribute(QStringLiteral("data"), QString::fromLatin1(effect->save_to_string().toBase64()));
  writer.writeEndElement();
  writer.writeEndDocument();
  file.close();

  if (file.error() != QFileDevice::NoError) {
    if (error) *error = QCoreApplication::translate("EffectPresets", "Could not write the preset file:\n%1").arg(file.fileName());
    return false;
  }
  return true;
}

}
}
