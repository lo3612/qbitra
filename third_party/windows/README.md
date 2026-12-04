# Windows runtime prerequisite

By the maintainer's choice on 2026-11-25, Qbitra does not redistribute the
Visual C++ CRT. Install the official x64 Microsoft Visual C++ Redistributable
separately. WINDOWS_RUNTIME_NOTICES.txt records this prerequisite and the
official download link. runtime-manifest.json intentionally lists no additional
DLLs; the Windows application archive contains only the reviewed Qt DLL set.

The complete-inventory verifier rejects CRT or DirectX DLLs left in an older
deployment. This exclusion avoids treating such files as implicitly covered by
Qt's notices or the application's GPL. Microsoft supplies and licenses the
external installer directly to its recipients.
