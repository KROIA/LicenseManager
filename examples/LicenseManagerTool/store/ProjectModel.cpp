#include "ProjectModel.h"

#include <QJsonArray>
#include <QRegularExpression>

#include <openssl/crypto.h>

#include <cmath>

namespace LicenseTool
{
	void wipeString(QString& s)
	{
		if (!s.isEmpty())
			OPENSSL_cleanse(s.data(), static_cast<size_t>(s.size()) * sizeof(QChar));
		s.clear();
	}

	void wipeBytes(QByteArray& b)
	{
		if (!b.isEmpty())
			OPENSSL_cleanse(b.data(), static_cast<size_t>(b.size()));
		b.clear();
	}

	void wipeStd(std::string& s)
	{
		if (!s.empty())
			OPENSSL_cleanse(&s[0], s.size());
		s.clear();
	}

	QString defaultHardwareSalt(const QString& name, const QString& projectId)
	{
		QString slug = name.toLower().replace(QRegularExpression("[^a-z0-9]+"), "-");
		slug.remove(QRegularExpression("^-+|-+$"));
		if (slug.isEmpty())
			{
			QString id = projectId;
			slug = id.remove('-').left(8);
		}
		return slug;
	}

	bool isValidPropertyKey(const QString& key)
	{
		static const QRegularExpression re(QRegularExpression::anchoredPattern("[a-z][a-z0-9_.]{0,39}"));
		return re.match(key).hasMatch();
	}

	void ProjectDocument::wipe()
	{
		wipeString(offlineKey.privatePem);
		wipeString(serverKey.privatePem);
		wipeString(appKeyHex);
		for (LicenseRecord& l : licenses)
		{
			wipeString(l.licenseId);
			wipeString(l.file);
		}
		for (Customer& c : customers)
		{
			wipeString(c.name);
			wipeString(c.company);
			wipeString(c.email);
			wipeString(c.orderRef);
			wipeString(c.notes);
		}
		*this = ProjectDocument();
	}

	namespace
	{
		QString key(const char* k) { return QString::fromLatin1(k); }

		struct Reader
		{
			QString error;
			bool fail(const QString& what)
			{
				if (error.isEmpty())
					error = what;
				return false;
			}
			bool str(const QJsonObject& o, const char* k, QString& out, bool required = false)
			{
				QJsonValue it = o.value(key(k));
				if (it.isUndefined())
					return required ? fail(QString("missing '%1'").arg(k)) : true;
				if (!it.isString())
					return fail(QString("'%1' must be a string").arg(k));
				out = it.toString();
				return true;
			}
			bool boolean(const QJsonObject& o, const char* k, bool& out)
			{
				QJsonValue it = o.value(key(k));
				if (it.isUndefined())
					return true;
				if (!it.isBool())
					return fail(QString("'%1' must be a boolean").arg(k));
				out = it.toBool();
				return true;
			}
			bool integer(const QJsonObject& o, const char* k, int& out, int min, int max)
			{
				QJsonValue it = o.value(key(k));
				if (it.isUndefined())
					return true;
				if (!it.isDouble())
					return fail(QString("'%1' must be a number").arg(k));
				double d = it.toDouble();
				if (!(d >= min && d <= max) || d != std::floor(d))
					return fail(QString("'%1' is out of range").arg(k));
				out = static_cast<int>(d);
				return true;
			}
			bool object(const QJsonObject& o, const char* k, QJsonObject& out, bool required = true)
			{
				QJsonValue it = o.value(key(k));
				if (it.isUndefined())
					return required ? fail(QString("missing '%1'").arg(k)) : true;
				if (!it.isObject())
					return fail(QString("'%1' must be an object").arg(k));
				out = it.toObject();
				return true;
			}
			bool array(const QJsonObject& o, const char* k, QJsonArray& out)
			{
				QJsonValue it = o.value(key(k));
				if (it.isUndefined())
					return fail(QString("missing '%1'").arg(k));
				if (!it.isArray())
					return fail(QString("'%1' must be an array").arg(k));
				out = it.toArray();
				return true;
			}
			bool stringMap(const QJsonObject& o, const char* k, QMap<QString, QString>& out)
			{
				QJsonObject m;
				if (!object(o, k, m, false))
					return false;
				for (auto it = m.begin(); it != m.end(); ++it)
				{
					if (!it.value().isString())
						return fail(QString("'%1' values must be strings").arg(k));
					out[it.key()] = it.value().toString();
				}
				return true;
			}
		};

		bool isHex64(const QString& s)
		{
			static const QRegularExpression re(QRegularExpression::anchoredPattern("[0-9a-f]{64}"));
			return re.match(s).hasMatch();
		}

		QJsonObject mapToJson(const QMap<QString, QString>& m)
		{
			QJsonObject o;
			for (auto it = m.begin(); it != m.end(); ++it)
				o[it.key()] = it.value();
			return o;
		}

		bool readKeyPair(Reader& r, const QJsonObject& keys, const char* k, KeyPair& out)
		{
			QJsonObject o;
			if (!r.object(keys, k, o))
				return false;
			return r.str(o, "privatePem", out.privatePem) && r.str(o, "publicPem", out.publicPem);
		}
	}

	QJsonObject ProjectDocument::toJson() const
	{
		QJsonObject modes;
		modes["offline"] = offlineMode;
		modes["online"] = onlineMode;
		QJsonObject hardware;
		hardware["components"] = hardwareComponents;
		hardware["salt"] = hardwareSalt;
		QJsonObject checksJson;
		checksJson["time"] = checks.time;
		checksJson["binding"] = checks.binding;
		checksJson["tpmKey"] = checks.tpmKey;
		checksJson["clock"] = checks.clock;
		checksJson["clockRegistry"] = checks.clockRegistry;
		checksJson["tpmClock"] = checks.tpmClock;
		checksJson["onlineComponents"] = checks.onlineComponents;
		QJsonObject codegen;
		codegen["fileName"] = codegenFileName;
		codegen["namespace"] = codegenNamespace;
		codegen["saveDir"] = codegenSaveDir;
		codegen["lastSavedPath"] = codegenLastSavedPath;
		codegen["lastSavedAt"] = codegenLastSavedAt;
		if (!codeHash.isEmpty())
		{
			codegen["codeHash"] = codeHash;
			codegen["codeSettings"] = codeSettings;
		}
		QJsonObject project;
		project["id"] = id;
		project["name"] = name;
		project["created"] = created;
		project["modes"] = modes;
		project["hardware"] = hardware;
		project["checks"] = checksJson;
		project["deliveryText"] = deliveryText;
		project["codegen"] = codegen;
		project["lastBackup"] = lastBackup;
		project["lastServerBackup"] = lastServerBackup;
		project["changedAt"] = changedAt;

		QJsonObject off, srv;
		off["privatePem"] = offlineKey.privatePem;
		off["publicPem"] = offlineKey.publicPem;
		srv["privatePem"] = serverKey.privatePem;
		srv["publicPem"] = serverKey.publicPem;
		QJsonObject keys;
		keys["offline"] = off;
		keys["server"] = srv;
		keys["appKeyHex"] = appKeyHex;

		QJsonObject server;
		server["instance"] = serverInstance;
		server["url"] = serverUrl;
		server["leaseDays"] = leaseDays;
		server["maxReleasesPer30Days"] = maxReleasesPer30Days;
		server["deployedAt"] = serverDeployedAt;
		if (requestLogMaxRows != 100000)
			server["requestLogMaxRows"] = requestLogMaxRows;
		if (serverProtocol != 1)
			server["protocol"] = serverProtocol;

		QJsonArray props;
		for (const Property& p : properties)
		{
			QJsonObject o;
			o["key"] = p.key;
			o["type"] = p.type;
			o["default"] = p.defaultValue;
			o["label"] = p.label;
			o["description"] = p.description;
			o["retired"] = p.retired;
			o["addedAt"] = p.addedAt;
			props.append(o);
		}
		QJsonArray tpls;
		for (const Template& t : templates)
		{
			QJsonObject o;
			o["name"] = t.name;
			o["kind"] = t.kind;
			o["seats"] = t.seats;
			o["validDays"] = t.validDays;
			o["values"] = mapToJson(t.values);
			tpls.append(o);
		}
		QJsonArray custs;
		for (const Customer& c : customers)
		{
			QJsonObject o;
			o["id"] = c.id;
			o["name"] = c.name;
			o["company"] = c.company;
			o["email"] = c.email;
			o["orderRef"] = c.orderRef;
			o["notes"] = c.notes;
			o["created"] = c.created;
			custs.append(o);
		}
		QJsonArray lics;
		for (const LicenseRecord& l : licenses)
		{
			QJsonObject o;
			o["hash"] = l.hash;
			o["licenseId"] = l.licenseId;
			o["kind"] = l.kind;
			o["customerId"] = l.customerId;
			o["template"] = l.templateName;
			o["values"] = mapToJson(l.values);
			o["seats"] = l.seats;
			o["validFrom"] = l.validFrom;
			o["validUntil"] = l.validUntil;
			o["hardwareId"] = l.hardwareId;
			o["wrappedKey"] = l.wrappedKey;
			o["file"] = l.file;
			if (!l.pcs.isEmpty())
			{
				QJsonArray pa;
				for (const SeatPc& p : l.pcs)
				{
					QJsonObject po;
					po["name"] = p.name;
					po["hardwareId"] = p.hardwareId;
					pa.append(po);
				}
				o["pcs"] = pa;
			}
			o["blocked"] = l.blocked;
			o["onServer"] = l.onServer;
			if (l.legacy)
				o["legacy"] = true;
			if (l.pending)
				o["pending"] = true;
			o["createdAt"] = l.createdAt;
			QJsonArray hist;
			for (const HistoryEntry& h : l.history)
			{
				QJsonObject ho;
				ho["at"] = h.at;
				ho["action"] = h.action;
				ho["detail"] = h.detail;
				hist.append(ho);
			}
			o["history"] = hist;
			lics.append(o);
		}

		QJsonObject doc;
		bool anyPcs = false;
		for (const LicenseRecord& l : licenses)
			anyPcs = anyPcs || !l.pcs.isEmpty();
		doc["format"] = anyPcs ? currentFormat : 1;
		doc["project"] = project;
		doc["keys"] = keys;
		doc["server"] = server;
		doc["properties"] = props;
		doc["templates"] = tpls;
		doc["customers"] = custs;
		doc["licenses"] = lics;
		return doc;
	}

	bool ProjectDocument::fromJson(const QJsonObject& json, ProjectDocument& out, QString* error)
	{
		Reader r;
		ProjectDocument d;
		auto done = [&](bool ok) {
			if (ok)
				out = d;
			else if (error)
				*error = r.error.isEmpty() ? QString("unexpected content") : r.error;
			return ok;
		};

		// format first: nothing else is interpreted for another version
		QJsonValue fit = json.value(key("format"));
		if (!fit.isDouble() || (fit.toDouble() != 1 && fit.toDouble() != currentFormat))
			return r.fail("unsupported format"), done(false);

		QJsonObject project, modes, hardware, codegen, keys, server;
		if (!r.object(json, "project", project) || !r.object(json, "keys", keys) || !r.object(json, "server", server))
			return done(false);
		if (!r.str(project, "id", d.id) || !r.str(project, "name", d.name, true) || !r.str(project, "created", d.created) ||
			!r.str(project, "deliveryText", d.deliveryText) || !r.str(project, "lastBackup", d.lastBackup))
			return done(false);
		if (project.contains("lastServerBackup") && !r.str(project, "lastServerBackup", d.lastServerBackup))   // optional: earlier files have none
			return done(false);
		if (project.contains("changedAt") && !r.str(project, "changedAt", d.changedAt))   // optional: files of earlier versions have none
			return done(false);
		if (!r.object(project, "modes", modes) || !r.boolean(modes, "offline", d.offlineMode) || !r.boolean(modes, "online", d.onlineMode))
			return done(false);
		if (!r.object(project, "hardware", hardware) || !r.integer(hardware, "components", d.hardwareComponents, 0, 0x1FF) ||
			!r.str(hardware, "salt", d.hardwareSalt))
			return done(false);
		{
			QJsonObject checks;
			auto oneOf = [&](const char* k, QString& out, std::initializer_list<const char*> allowed) {
				if (!r.str(checks, k, out))
					return false;
				for (const char* a : allowed)
					if (out == a)
						return true;
				return r.fail(QString("'%1' has an unknown value").arg(k));
			};
			if (!r.object(project, "checks", checks, false) ||
				!oneOf("time", d.checks.time, {"off", "optional", "required"}) ||
				!oneOf("binding", d.checks.binding, {"off", "optional", "required"}) ||
				!oneOf("tpmKey", d.checks.tpmKey, {"off", "preferred", "required"}) ||
				!r.boolean(checks, "clock", d.checks.clock) || !r.boolean(checks, "clockRegistry", d.checks.clockRegistry) ||
				!r.boolean(checks, "tpmClock", d.checks.tpmClock) ||
				!r.integer(checks, "onlineComponents", d.checks.onlineComponents, 0, 0x1FF))
				return done(false);
			if (d.checks.tpmKey != "off" && d.checks.binding == "off")
				return r.fail("'tpmKey' needs binding"), done(false);
		}
		if (!r.object(project, "codegen", codegen) || !r.str(codegen, "fileName", d.codegenFileName) ||
			!r.str(codegen, "namespace", d.codegenNamespace) || !r.str(codegen, "saveDir", d.codegenSaveDir) ||
			!r.str(codegen, "lastSavedPath", d.codegenLastSavedPath) || !r.str(codegen, "lastSavedAt", d.codegenLastSavedAt))
			return done(false);
		if (!r.str(codegen, "codeHash", d.codeHash) || !r.object(codegen, "codeSettings", d.codeSettings, false))   // optional: earlier files have none
			return done(false);

		if (!readKeyPair(r, keys, "offline", d.offlineKey) || !readKeyPair(r, keys, "server", d.serverKey) ||
			!r.str(keys, "appKeyHex", d.appKeyHex))
			return done(false);
		if (!d.appKeyHex.isEmpty() && !isHex64(d.appKeyHex))
			return r.fail("'appKeyHex' must be 64 lowercase hex characters"), done(false);

		if (!r.str(server, "instance", d.serverInstance) || !r.str(server, "url", d.serverUrl) ||
			!r.str(server, "deployedAt", d.serverDeployedAt) ||
			!r.integer(server, "leaseDays", d.leaseDays, 1, 3650) ||
			!r.integer(server, "maxReleasesPer30Days", d.maxReleasesPer30Days, 0, 100000) ||
			!r.integer(server, "requestLogMaxRows", d.requestLogMaxRows, 0, 2000000) ||   // optional like protocol
			!r.integer(server, "protocol", d.serverProtocol, 1, 1000))   // optional: files of earlier versions have none
			return done(false);

		QJsonArray arr;
		if (!r.array(json, "properties", arr))
			return done(false);
		for (const QJsonValue& v : arr)
		{
			if (!v.isObject())
				return r.fail("property must be an object"), done(false);
			QJsonObject o = v.toObject();
			Property p;
			if (!r.str(o, "key", p.key, true) || !r.str(o, "type", p.type, true) || !r.str(o, "default", p.defaultValue) ||
				!r.str(o, "label", p.label) || !r.str(o, "description", p.description) ||
				!r.boolean(o, "retired", p.retired) || !r.str(o, "addedAt", p.addedAt))
				return done(false);
			if (!isValidPropertyKey(p.key))
				return r.fail("invalid property key"), done(false);
			if (p.type != "bool" && p.type != "int" && p.type != "text")
				return r.fail("invalid property type"), done(false);
			for (const Property& q : d.properties)
				if (q.key == p.key)
					return r.fail("duplicate property key"), done(false);
			d.properties.append(p);
		}

		if (!r.array(json, "templates", arr))
			return done(false);
		for (const QJsonValue& v : arr)
		{
			if (!v.isObject())
				return r.fail("template must be an object"), done(false);
			QJsonObject o = v.toObject();
			Template t;
			if (!r.str(o, "name", t.name, true) || !r.str(o, "kind", t.kind, true) ||
				!r.integer(o, "seats", t.seats, 0, 1000000) || !r.integer(o, "validDays", t.validDays, 0, 100000) ||
				!r.stringMap(o, "values", t.values))
				return done(false);
			if (t.kind != "offline" && t.kind != "online")
				return r.fail("invalid template kind"), done(false);
			d.templates.append(t);
		}

		if (!r.array(json, "customers", arr))
			return done(false);
		for (const QJsonValue& v : arr)
		{
			if (!v.isObject())
				return r.fail("customer must be an object"), done(false);
			QJsonObject o = v.toObject();
			Customer c;
			if (!r.str(o, "id", c.id, true) || !r.str(o, "name", c.name) || !r.str(o, "company", c.company) ||
				!r.str(o, "email", c.email) || !r.str(o, "orderRef", c.orderRef) || !r.str(o, "notes", c.notes) ||
				!r.str(o, "created", c.created))
				return done(false);
			d.customers.append(c);
		}

		if (!r.array(json, "licenses", arr))
			return done(false);
		for (const QJsonValue& v : arr)
		{
			if (!v.isObject())
				return r.fail("license must be an object"), done(false);
			QJsonObject o = v.toObject();
			LicenseRecord l;
			if (!r.str(o, "hash", l.hash, true) || !r.str(o, "licenseId", l.licenseId) || !r.str(o, "kind", l.kind, true) ||
				!r.str(o, "customerId", l.customerId) || !r.str(o, "template", l.templateName) ||
				!r.stringMap(o, "values", l.values) || !r.integer(o, "seats", l.seats, 0, 1000000) ||
				!r.str(o, "validFrom", l.validFrom) || !r.str(o, "validUntil", l.validUntil) ||
				!r.str(o, "hardwareId", l.hardwareId) || !r.boolean(o, "wrappedKey", l.wrappedKey) ||
				!r.str(o, "file", l.file) || !r.boolean(o, "blocked", l.blocked) || !r.boolean(o, "onServer", l.onServer) ||
				!r.boolean(o, "legacy", l.legacy) || !r.boolean(o, "pending", l.pending) || !r.str(o, "createdAt", l.createdAt))
				return done(false);
			if (!isHex64(l.hash))
				return r.fail("invalid license hash"), done(false);
			if (l.kind != "offline" && l.kind != "online")
				return r.fail("invalid license kind"), done(false);
			QJsonArray hist;
			if (!r.array(o, "history", hist))
				return done(false);
			for (const QJsonValue& hv : hist)
			{
				if (!hv.isObject())
					return r.fail("history entry must be an object"), done(false);
				QJsonObject ho = hv.toObject();
				HistoryEntry h;
				if (!r.str(ho, "at", h.at) || !r.str(ho, "action", h.action) || !r.str(ho, "detail", h.detail))
					return done(false);
				l.history.append(h);
			}
			if (o.contains("pcs"))
			{
				QJsonArray pa;
				if (!r.array(o, "pcs", pa))
					return done(false);
				if (pa.size() > kMaxSeatPcs)
					return r.fail("too many PCs in a license"), done(false);
				for (const QJsonValue& pv : pa)
				{
					if (!pv.isObject())
						return r.fail("pc must be an object"), done(false);
					QJsonObject po = pv.toObject();
					SeatPc p;
					if (!r.str(po, "name", p.name, true) || !r.str(po, "hardwareId", p.hardwareId, true))
						return done(false);
					if (p.name != p.name.trimmed() || p.name.isEmpty() || p.name.size() > 64)
						return r.fail("invalid PC name"), done(false);
					if (!isHex64(p.hardwareId))
						return r.fail("invalid PC hardware id"), done(false);
					for (const SeatPc& q : l.pcs)
						if (q.hardwareId == p.hardwareId || q.name.compare(p.name, Qt::CaseInsensitive) == 0)
							return r.fail("duplicate PC"), done(false);
					l.pcs.append(p);
				}
			}
			d.licenses.append(l);
		}
		return done(true);
	}
}
