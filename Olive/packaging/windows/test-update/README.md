# Local updater test

This folder has a local mock GitHub release server for testing the
OlivePLUS updater without publishing a GitHub release.

The test assets in `update-test/release` are version `1.1.3` builds. The
normal packages in the repository root are version `1.1.2` builds.

## Start the mock release server

From the repository root:

```bash
py -3 Olive/packaging/windows/test-update/mock_release_server.py
```

The server listens on `http://127.0.0.1:8765`. Its API URL is:

```
http://127.0.0.1:8765/releases/latest
```

The updater uses this local API only when `OLIVEPLUS_UPDATE_API_URL` is set
to a loopback HTTP URL. Normal builds still use GitHub.

## Test the installed update flow

1. Install `OlivePLUS-windows-x64-setup.exe` from the repository root
   (version `1.1.2`).
2. Start the installed app with the local API override:

   Git Bash:

   ```bash
   OLIVEPLUS_UPDATE_API_URL=http://127.0.0.1:8765/releases/latest \
     "/c/Program Files/OlivePLUS/olive-editor.exe"
   ```

   PowerShell:

   ```powershell
   $env:OLIVEPLUS_UPDATE_API_URL = "http://127.0.0.1:8765/releases/latest"
   & "C:\Program Files\OlivePLUS\olive-editor.exe"
   ```

3. In OlivePLUS, select **Help > Check for Updates**.
4. Click **Download & Install**.
5. Approve the Windows administrator prompt.
6. Wait for the app to close, update, and restart.
7. Check **Help > About OlivePLUS**. It should show version `1.1.3`.

## Test the portable update flow

1. Extract `OlivePLUS-windows-x64.zip` from the repository root to a folder,
   for example `update-test\portable-1.1.2`.
2. Start the extracted app with the local API override:

   Git Bash:

   ```bash
   OLIVEPLUS_UPDATE_API_URL=http://127.0.0.1:8765/releases/latest \
     ./update-test/portable-1.1.2/OlivePLUS/olive-editor.exe
   ```

   PowerShell:

   ```powershell
   $env:OLIVEPLUS_UPDATE_API_URL = "http://127.0.0.1:8765/releases/latest"
   & "E:\olivePLUS\update-test\portable-1.1.2\OlivePLUS\olive-editor.exe"
   ```

3. In OlivePLUS, select **Help > Check for Updates**.
4. Click **Download & Update**.
5. The app closes, the portable updater replaces the files, and the app
   restarts.
6. Check **Help > About OlivePLUS**. It should show version `1.1.3`.

## Optional checksum failure test

Edit `update-test/release/SHA256SUMS.txt` and change one hex character in
the entry for the package you test. Then run the flow again. The updater
must show a checksum error, delete the downloaded file, and not install it.
Restore the original checksum file after the test.
