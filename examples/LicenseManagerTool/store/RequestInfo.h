#pragma once
// Live feedback for the request code field of the "New offline license" dialog (spec 7.1).
// Qt Core and the library only; no widgets.

#include <QString>

namespace LicenseTool
{
	struct RequestInfo
	{
		enum Kind
		{
			notBound,        // field empty
			whitespaceOnly,  // only spaces or line breaks: nothing to bind to
			boundWrapped,    // request code with machine key
			boundNoKey,      // bare hardware id
			invalid,
			typo
		};
		Kind kind = notBound;
		bool hasTpmKey = false;     // LMREQ2: the request carries a TPM key
		QString hardwareIdPrefix;   // first 12 characters, for display; never the machine key
		// Mirrors ProjectOps: with bind a request is required; without bind there must be none.
		bool canIssue(bool bind) const
		{
			if (bind)
				return kind == boundWrapped || kind == boundNoKey;
			return kind == notBound || kind == whitespaceOnly;
		}
		QString text() const;       // sentence for the dialog
	};

	RequestInfo analyzeRequest(const QString& text);
}
