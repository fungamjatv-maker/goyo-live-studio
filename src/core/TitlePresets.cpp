// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/TitlePresets.h"

#include "core/TitleDesign.h"

#include <obs.hpp>

#include <QByteArray>
#include <QString>
#include <QStringDecoder>
#include <QStringList>

#include <algorithm>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#elif defined(_WIN32)
#include <windows.h>
#endif

namespace goyo::core::titles {

namespace {

constexpr size_t kMaxPresets = 5000;

QString decodeKorean(const QByteArray &bytes)
{
#ifdef __APPLE__
	CFStringRef s = CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8 *>(bytes.constData()), bytes.size(),
						kCFStringEncodingDOSKorean, false);
	if (s) {
		const QString out = QString::fromCFString(s);
		CFRelease(s);
		return out;
	}
#elif defined(_WIN32)
	const int n = MultiByteToWideChar(949, MB_ERR_INVALID_CHARS, bytes.constData(), int(bytes.size()), nullptr, 0);
	if (n > 0) {
		std::wstring w(size_t(n), L'\0');
		MultiByteToWideChar(949, 0, bytes.constData(), int(bytes.size()), w.data(), n);
		return QString::fromStdWString(w);
	}
#endif
	return QString::fromLatin1(bytes);
}

QString decode(const std::string &data)
{
	const QByteArray bytes = QByteArray::fromStdString(data);
	if (const auto bom = QStringConverter::encodingForData(bytes)) {
		QStringDecoder d(*bom);
		return d.decode(bytes);
	}
	QStringDecoder utf8(QStringConverter::Utf8);
	const QString text = utf8.decode(bytes);
	return utf8.hasError() ? decodeKorean(bytes) : text;
}

std::vector<QStringList> parseCsv(const QString &text)
{
	// 구분 글자: 첫 줄(따옴표 밖)에 가장 많은 것
	const QChar kinds[] = {QLatin1Char(','), QLatin1Char(';'), QLatin1Char('\t')};
	int counts[3] = {};
	bool quoted = false;
	for (const QChar c : text) {
		if (c == QLatin1Char('"'))
			quoted = !quoted;
		else if (!quoted && (c == QLatin1Char('\n') || c == QLatin1Char('\r')))
			break;
		for (int k = 0; k < 3 && !quoted; ++k)
			counts[k] += c == kinds[k];
	}
	const QChar separator = kinds[std::max_element(counts, counts + 3) - counts];

	std::vector<QStringList> rows;
	QStringList row;
	QString cell;
	quoted = false;
	const auto endRow = [&]() {
		row << cell;
		cell.clear();
		if (std::any_of(row.begin(), row.end(), [](const QString &c) { return !c.trimmed().isEmpty(); }))
			rows.push_back(row);
		row.clear();
	};
	for (qsizetype i = 0; i < text.size(); ++i) {
		const QChar c = text[i];
		if (quoted) {
			if (c != QLatin1Char('"'))
				cell += c;
			else if (i + 1 < text.size() && text[i + 1] == QLatin1Char('"'))
				cell += text[++i];
			else
				quoted = false;
		} else if (c == QLatin1Char('"') && cell.isEmpty()) {
			quoted = true;
		} else if (c == separator) {
			row << cell;
			cell.clear();
		} else if (c == QLatin1Char('\n') || c == QLatin1Char('\r')) {
			if (c == QLatin1Char('\r') && i + 1 < text.size() && text[i + 1] == QLatin1Char('\n'))
				++i;
			endRow();
		} else {
			cell += c;
		}
	}
	endRow();
	return rows;
}

} // namespace

std::vector<TextPreset> textPresets(obs_data_t *settings)
{
	std::vector<TextPreset> list;
	OBSDataArrayAutoRelease array = obs_data_get_array(settings, "presets");
	for (size_t i = 0; array && i < obs_data_array_count(array); ++i) {
		OBSDataAutoRelease item = obs_data_array_item(array, i);
		TextPreset p;
		for (obs_data_item_t *e = obs_data_first(item); e; obs_data_item_next(&e))
			if (obs_data_item_gettype(e) == OBS_DATA_STRING)
				p[obs_data_item_get_name(e)] = obs_data_item_get_string(e);
		list.push_back(std::move(p));
	}
	return list;
}

void setTextPresets(obs_data_t *settings, const std::vector<TextPreset> &list)
{
	OBSDataArrayAutoRelease array = obs_data_array_create();
	for (const TextPreset &p : list) {
		OBSDataAutoRelease item = obs_data_create();
		for (const auto &[key, text] : p)
			obs_data_set_string(item, key.c_str(), text.c_str());
		obs_data_array_push_back(array, item);
	}
	obs_data_set_array(settings, "presets", array);
}

int currentPreset(obs_data_t *settings)
{
	return int(obs_data_get_int(settings, "preset")) - 1;
}

void setCurrentPreset(obs_data_t *settings, int index)
{
	obs_data_set_int(settings, "preset", index + 1);
}

TextPreset presetFrom(obs_data_t *settings)
{
	TextPreset p;
	for (const Field &f : fieldsOf(settings))
		p[f.key] = fieldText(settings, f.key);
	return p;
}

void applyPreset(obs_data_t *settings, const TextPreset &preset, const std::string &skip)
{
	for (const auto &[key, text] : preset)
		if (key != skip)
			setFieldText(settings, key, text);
}

std::string presetLabel(const TextPreset &preset, const std::vector<Field> &fields)
{
	QStringList parts;
	for (const Field &f : fields) {
		const auto it = preset.find(f.key);
		const QString text = it == preset.end() ? QString() : QString::fromStdString(it->second).simplified();
		if (!text.isEmpty())
			parts << text;
	}
	QString label = parts.join(QStringLiteral(" - "));
	if (label.size() > 60)
		label = label.left(59) + QChar(0x2026);
	return label.toStdString();
}

std::string presetsToCsv(const std::vector<TextPreset> &list, const std::vector<Field> &fields)
{
	const auto quote = [](std::string s) {
		if (s.find_first_of(",;\t\"\r\n") == std::string::npos)
			return s;
		for (size_t i = 0; (i = s.find('"', i)) != std::string::npos; i += 2)
			s.insert(i, 1, '"');
		return '"' + s + '"';
	};
	std::string out = "\xEF\xBB\xBF";
	for (size_t i = 0; i < fields.size(); ++i)
		out += (i ? "," : "") + quote(fields[i].label);
	out += "\r\n";
	for (const TextPreset &p : list) {
		for (size_t i = 0; i < fields.size(); ++i) {
			const auto it = p.find(fields[i].key);
			out += (i ? "," : "") + quote(it == p.end() ? std::string() : it->second);
		}
		out += "\r\n";
	}
	return out;
}

std::vector<TextPreset> presetsFromCsv(const std::string &bytes, const std::vector<Field> &fields)
{
	const std::vector<QStringList> rows = parseCsv(decode(bytes));
	if (rows.empty() || fields.empty())
		return {};
	std::vector<int> column(fields.size(), -1);
	bool header = false;
	for (size_t f = 0; f < fields.size(); ++f)
		for (int c = 0; c < int(rows[0].size()) && column[f] < 0; ++c) {
			QString name = rows[0][c].trimmed();
			if (name.endsWith(QLatin1String(".Text"), Qt::CaseInsensitive)) // vMix의 글자 이름
				name.chop(5);
			const bool taken = std::find(column.begin(), column.end(), c) != column.end();
			if (!taken && name.compare(QString::fromStdString(fields[f].label), Qt::CaseInsensitive) == 0) {
				column[f] = c;
				header = true;
			}
		}
	if (!header)
		for (size_t f = 0; f < fields.size(); ++f)
			column[f] = int(f);
	std::vector<TextPreset> list;
	for (size_t r = header ? 1 : 0; r < rows.size() && list.size() < kMaxPresets; ++r) {
		TextPreset p;
		bool any = false;
		for (size_t f = 0; f < fields.size(); ++f) {
			if (column[f] < 0)
				continue; // 표에 없는 글자는 고를 때 바꾸지 않는다
			const QString text = rows[r].value(column[f]);
			any = any || !text.trimmed().isEmpty();
			p[fields[f].key] = text.toStdString();
		}
		if (any)
			list.push_back(std::move(p));
	}
	return list;
}

} // namespace goyo::core::titles
