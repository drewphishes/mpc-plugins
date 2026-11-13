# Setting up a new computer

Do this **once** on each computer you want to make plugins on. After that, open the
`mpc-plugins` project in the Claude app and click **+** to start a session.

## 1. Install the GitHub CLI and log in

Mac:

```bash
brew install gh
```

Windows: download it from https://cli.github.com instead.

Then log in:

```bash
gh auth login
```

Answers: `GitHub.com` → `HTTPS` → `Y` → `Login with a web browser`. Copy the one-time
code, press Enter, paste the code in the browser and click **Authorize GitHub CLI**.

## 2. Download your repo

```bash
gh repo clone drewphishes/mpc-plugins
```

## 3. Connect inMusic's SDK (for SDK updates)

```bash
cd mpc-plugins && git remote add upstream https://github.com/inmusic-software/mpc-plugin-builder-sdk.git
```

## 4. Open it in the Claude app

Add the `mpc-plugins` folder as a project in the Claude app (Code tab). CLAUDE.local.md
comes with the download, so Claude already knows your manufacturer name and sync rules.
The first build sets up the compilers it needs (see `docs/building.md`).

---

## Every time

- **Starting:** click **+** on the project. Claude pulls your latest work first.
- **Leaving a computer:** say **"I'm done"** so your work is pushed to GitHub.
- **SDK updates from inMusic:** `git pull upstream main`, then `git push`.
