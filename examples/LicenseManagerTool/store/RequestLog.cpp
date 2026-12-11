#include "RequestLog.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

namespace LicenseTool
{
	namespace
	{
		bool rowFrom(const QJsonArray& a, LogRow& r)
		{
			if (a.size() != 6 || !a[0].isDouble())
				return false;
			for (int i = 1; i < 6; ++i)
				if (!a[i].isString())
					return false;
			r.id = static_cast<qint64>(a[0].toDouble());
			r.at = a[1].toString();
			r.hash = a[2].toString();
			r.hardwareId = a[3].toString();
			r.endpoint = a[4].toString();
			r.result = a[5].toString();
			return r.id > 0;
		}
	}

	QByteArray RequestLog::segmentPlain(int from, int to) const
	{
		QJsonArray rows;
		for (int i = from; i < to; ++i)
		{
			const LogRow& r = m_rows[i];
			rows.append(QJsonArray{ static_cast<double>(r.id), r.at, r.hash, r.hardwareId, r.endpoint, r.result });
		}
		return QJsonDocument(QJsonObject{ { "offset", static_cast<double>(m_offset) }, { "rows", rows } }).toJson(QJsonDocument::Compact);
	}

	bool RequestLog::fromPlain(const QByteArray& plain)
	{
		QJsonParseError pe;
		const QJsonDocument d = QJsonDocument::fromJson(plain, &pe);
		if (pe.error != QJsonParseError::NoError || !d.isObject() || !d.object().value("rows").isArray())
			return false;
		QList<LogRow> rows;
		const QJsonArray arr = d.object().value("rows").toArray();
		for (const QJsonValue& v : arr)
		{
			LogRow r;
			if (!v.isArray() || !rowFrom(v.toArray(), r) || (!rows.isEmpty() && r.id <= rows.last().id))
				return false;
			rows.append(r);
		}
		const qint64 floor = lastId();
		for (const LogRow& r : rows)
			if (r.id > floor)
				m_rows.append(r);
		m_offset = qMax(m_offset, static_cast<qint64>(d.object().value("offset").toDouble()));
		return true;
	}

	bool RequestLog::parseServerRows(const QJsonArray& rows, QList<LogRow>& out, QString* error)
	{
		out.clear();
		for (const QJsonValue& v : rows)
		{
			const QJsonObject o = v.toObject();
			LogRow r;
			r.id = static_cast<qint64>(o.value("id").toDouble());
			r.at = o.value("at").toString();
			r.hash = o.value("hash").toString();
			r.hardwareId = o.value("hardwareId").toString();
			r.endpoint = o.value("endpoint").toString();
			r.result = o.value("result").toString();
			if (!v.isObject() || r.id <= 0 || (!out.isEmpty() && r.id <= out.last().id))
			{
				if (error)
					*error = "a log row is malformed or out of order";
				out.clear();
				return false;
			}
			out.append(r);
		}
		return true;
	}

	qint64 RequestLog::lostBefore(qint64 lastStoredId, qint64 firstFetchedId)
	{
		return firstFetchedId > lastStoredId + 1 ? firstFetchedId - lastStoredId - 1 : 0;
	}

	RequestLog::Batch RequestLog::append(const QList<LogRow>& fetched, const std::function<bool(RequestLog&)>& save)
	{
		Batch b;
		const qint64 before = lastId();
		const int oldSize = m_rows.size(), oldArchived = m_archived;
		for (const LogRow& r : fetched)
			if (r.id > lastId())
				m_rows.append(r);
		if (m_rows.size() == oldSize)
			return b;   // nothing new: nothing to save, nothing to clear
		const qint64 lost = oldSize == 0 ? 0 : lostBefore(before, m_rows[oldSize].id);
		if (!save(*this))
		{
			m_rows.erase(m_rows.begin() + oldSize, m_rows.end());
			m_archived = oldArchived;
			return b;
		}
		b.saved = true;
		b.lost = lost;
		b.clearUpto = lastId();
		return b;
	}

	QMap<QString, LogSummary> summarize(const QList<LogRow>& rows)
	{
		QMap<QString, LogSummary> out;
		for (const LogRow& r : rows)
		{
			LogSummary& s = out[r.hash];
			++s.requests;
			if (r.result == "no_seats")
				++s.noSeats;
			if (r.result == "not_listed")
				++s.notListed;
			if (!r.hardwareId.isEmpty())
				++s.hardware[r.hardwareId];
			if (r.at > s.lastAt)
				s.lastAt = r.at;
		}
		return out;
	}
}
