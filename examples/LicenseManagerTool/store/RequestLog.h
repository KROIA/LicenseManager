#pragma once
// The server's request log (LM-62), kept offline in an encrypted side file next to the project (<project>.lmlog,
// the project's key). Qt Core only, so the download logic is unit-tested without the network.

#include <QByteArray>
#include <QJsonArray>
#include <QList>
#include <QMap>
#include <QString>
#include <functional>

namespace LicenseTool
{
	struct LogRow
	{
		qint64 id = 0;
		QString at, hash, hardwareId, endpoint, result;   // endpoint lease|release|status; hardwareId may be empty
	};

	class RequestLog
	{
	public:
		static QString magic() { return QStringLiteral("LMREQLOG"); }
		static QString fileFor(const QString& projectPath) { return projectPath + ".lmlog"; }
		static const int kBatch = 5000;
		static const int kRotateRows = 200000;   // the current file moves to an archive file above this many rows (Qt 5 JSON limit)

		const QList<LogRow>& rows() const { return m_rows; }
		qint64 lastId() const { return m_rows.isEmpty() ? 0 : m_rows.last().id; }
		void clear() { m_rows.clear(); m_archived = 0; m_offset = 0; }

		// Local id = server id + offset. A server whose ids restarted (deleted, recreated, moved) gets a new offset, so the
		// local ids stay unique and increasing. lastServerId() is what the next fetch continues after.
		qint64 offset() const { return m_offset; }
		qint64 lastServerId() const { return lastId() - m_offset; }
		void resetServer() { m_offset = lastId(); }
		// The first archived() rows live in archive files, the others in the current file.
		int archived() const { return m_archived; }
		void setArchived(int n) { m_archived = n; }

		// Plain text of a file (before encryption): {"offset":N,"rows":[[id,at,hash,hardwareId,endpoint,result],...]}.
		// toPlain: the rows of the current file. segmentPlain: rows [from, to). Empty on a JSON size failure.
		QByteArray toPlain() const { return segmentPlain(m_archived, m_rows.size()); }
		QByteArray segmentPlain(int from, int to) const;
		// Appends the rows of one file that are above lastId() (a row can be in an archive and in the current file after a
		// crash). False and nothing changed when the file is malformed.
		bool fromPlain(const QByteArray& plain);

		// Reads the `rows` of a log-fetch answer; false when a row is malformed or the ids do not increase.
		static bool parseServerRows(const QJsonArray& rows, QList<LogRow>& out, QString* error = nullptr);

		// Rows the server dropped (cap) between the last stored id and the first fetched one.
		static qint64 lostBefore(qint64 lastStoredId, qint64 firstFetchedId);

		struct Batch
		{
			bool saved = false;      // false: nothing changed, do not clear on the server
			qint64 lost = 0;         // rows missing before this batch
			qint64 clearUpto = 0;    // highest id now safely stored (what log-clear may delete), 0 = nothing
		};
		// Appends rows with an id above lastId() and calls save(*this). When save fails the log is rolled back and
		// clearUpto stays 0: the server is cleared only after a successful save. `lost` counts only when something was
		// stored before (a fresh copy without the file starts at whatever the server holds).
		Batch append(const QList<LogRow>& fetched, const std::function<bool(RequestLog&)>& save);

	private:
		QList<LogRow> m_rows;
		int m_archived = 0;
		qint64 m_offset = 0;
	};

	// Per license: what the abuse check looks at.
	struct LogSummary
	{
		int requests = 0, noSeats = 0, notListed = 0;
		QMap<QString, int> hardware;   // distinct hardware ids (key) with their request count
		QString lastAt;
	};
	// Summary per license hash of the given rows (the page passes the filtered ones).
	QMap<QString, LogSummary> summarize(const QList<LogRow>& rows);
}
