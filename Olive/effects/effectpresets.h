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

#ifndef EFFECTPRESETS_H
#define EFFECTPRESETS_H

#include <QByteArray>
#include <QString>
#include <QVector>

class Effect;
class EffectMeta;

struct EffectPreset {
  QString name;
  QByteArray data;
};

namespace olive {
namespace EffectPresets {

QString PresetEffectKey(const EffectMeta* meta);
QVector<EffectPreset> List(const EffectMeta* meta);
bool Exists(const EffectMeta* meta, const QString& name);
bool Save(Effect* effect, const QString& name, QString* error = nullptr);

}
}

#endif // EFFECTPRESETS_H
