// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/Prefs.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStringList>

namespace goyo::ui::prefs {

namespace {

const QStringList kGroups = {QStringLiteral("display"), QStringLiteral("options"),
			     QStringLiteral("alerts"), QStringLiteral("web")};

// 이 묶음에 있는 키 (다른 기능이 쓰는 같은 묶음의 키는 건드리지 않게 앞 글자로만 고른다)
QStringList keys()
{
	QStringList out;
	for (const QString &k : QSettings().allKeys())
		if (kGroups.contains(k.section(QLatin1Char('/'), 0, 0)))
			out << k;
	return out;
}

} // namespace

QVariant value(const char *key, const QVariant &def)
{
	return QSettings().value(QLatin1String(key), def);
}

void setValue(const char *key, const QVariant &v)
{
	QSettings().setValue(QLatin1String(key), v);
}

bool flag(const Flag &f)
{
	return value(f.key, f.def).toBool();
}

void setFlag(const Flag &f, bool on)
{
	setValue(f.key, on);
}

QColor previewColour()
{
	return QColor(value("display/previewColour", QStringLiteral("#ec8a13")).toString());
}

QColor outputColour()
{
	return QColor(value("display/outputColour", QStringLiteral("#1e9c3b")).toString());
}

QString colourStyle()
{
	return QStringLiteral("QWidget#MonitorHeader[kind=\"preview\"], QWidget#TileHeader[state=\"preview\"] { background-color: %1; }\n"
			      "QWidget#MonitorHeader[kind=\"program\"], QWidget#TileHeader[state=\"program\"] { background-color: %2; }\n"
			      "QFrame#InputTile[state=\"preview\"] { border: 1px solid %1; }\n"
			      "QFrame#InputTile[state=\"program\"] { border: 1px solid %2; }\n")
		.arg(previewColour().name(), outputColour().name());
}

bool exportTo(const QString &file)
{
	QJsonObject o;
	for (const QString &k : keys())
		o.insert(k, QSettings().value(k).toString());
	QFile f(file);
	return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) > 0;
}

bool importFrom(const QString &file)
{
	QFile f(file);
	if (!f.open(QIODevice::ReadOnly))
		return false;
	const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
	if (!doc.isObject())
		return false;
	reset();
	const QJsonObject o = doc.object();
	for (auto it = o.begin(); it != o.end(); ++it)
		if (kGroups.contains(it.key().section(QLatin1Char('/'), 0, 0)))
			QSettings().setValue(it.key(), it.value().toString());
	return true;
}

void reset()
{
	for (const QString &k : keys())
		QSettings().remove(k);
}

} // namespace goyo::ui::prefs
