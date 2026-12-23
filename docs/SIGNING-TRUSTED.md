# Getting a trusted signature (no Windows warning, no Defender false alarm)

Microsoft Defender's machine-learning check (`Wacatac.B!ml`) flags new, self-signed BITTI builds. It is a false alarm, but rebuilding does not clear it. The real fix is a signature Windows already trusts. Two routes, both prepared.

## Route A — Microsoft Store (free, best for users)
Microsoft signs the package itself, so there is no warning and no Defender flag.

1. Create a Microsoft **Partner Center** developer account: https://partner.microsoft.com/dashboard/registration (one-time fee, about USD 19 / ₹1,600).
2. In Partner Center → **Apps and games** → reserve the name **BITTI**.
3. Open **Product identity** and copy three values:
   - Package/Identity/**Name** (e.g. `12345Manoj.BITTI`)
   - Package/Identity/**Publisher** (e.g. `CN=ABCD1234-...`)
   - Publisher **display name**
4. GitHub → Actions → **store-package** → **Run workflow**, paste those three values. It builds `BITTI-<v>-store.msix`.
5. Download the MSIX from the run's artifacts and upload it in Partner Center → **Packages** → submit for certification.
6. After it goes live, add the Store link to the page and README.

## Route B — SignPath Foundation (free, faster, shows "SignPath Foundation" as publisher)
For open-source projects. No warning once approved.

1. Apply at https://signpath.org/apply (BITTI is open-source and released, which they require).
2. When approved, add their signing step to `tools/sign-release.sh` (they give the exact command) in place of the self-signed Authenticode step.

## Meanwhile
- Report this specific false alarm to Microsoft so Defender stops flagging it for everyone, usually within a day: https://www.microsoft.com/en-us/wdsi/filesubmission (needs your Microsoft sign-in; attach the setup, mark "incorrectly detected").
- Until a trusted signature is live, the Windows release stays at the last build Defender accepted.
