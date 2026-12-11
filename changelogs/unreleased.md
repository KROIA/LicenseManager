# Unreleased

## API

| Tag | Change |
|---:|---|
| ![feature] | `LicenseServer::Result::notListed`: an unlisted PC (server `no_seats` with reason `not_listed`) is told apart from "all seats in use". `checkLease` treats it like noSeats (cached lease deleted, wrongMachine), `serverResult` says notListed. Older servers keep giving noSeats. `LicenseServer::mapError` is now public (testable) (LM-59, #10) |
| ![feature] | Leases carry the license's own end as signed field `licenseValidUntil` ("" = no end); `License::getLicenseValidUntil()`. `validUntil` keeps its meaning (enforced lease end). Optional field: libraries 2.0.x/2.1.0 accept such leases. Needs a Worker redeploy; until then the getter returns "" (LM-60, #11) |

## UI / UX

| Tag | Change |
|---:|---|
| ![feature] | Tool: the new license dialog, the re-issue dialog and the online "Change validity" dialog (Validity... button of a license) get a calendar picker button for "Valid from" and "Valid until", and "+30 days" / "+365 days" buttons for "Valid until" (counted from the Valid from date, today when empty). The fields stay free text, empty means no date (LM-56). |
| ![feature] | Tool: Licenses page: click a column header to sort the list (click again to reverse); the state "Expired" is shown in red; the Seats column shows a usage bar with "in use / seats" for licenses read from the server (LM-57). |
