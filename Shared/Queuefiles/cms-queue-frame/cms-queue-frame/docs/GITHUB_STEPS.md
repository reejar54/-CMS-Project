# Getting this onto GitHub and sharing with your team

## One-time setup
```
git config --global user.name  "Juan [Lastname]"
git config --global user.email "you@example.com"     # use the email on your GitHub account
```

## A. Your team already has a repo (most likely)
1. Ask a teammate for the repo URL, and make sure they added you under
   *Settings → Collaborators* (or accept the email invitation).
2. Clone it, make a branch, and put your work in its own folder:
```
git clone https://github.com/<owner>/<repo>.git
cd <repo>
git checkout -b juan/queue-and-header-toggle
```
3. Copy this project's contents into a folder such as `queue_frame/` inside the repo
   (own folder = no merge conflicts with teammates' files).
4. Commit and push:
```
git add queue_frame
git status                       # check only the files you expect are listed
git commit -m "Queue library and header toggle framing, with tests"
git push -u origin juan/queue-and-header-toggle
```
5. On GitHub click **Compare & pull request**, pick a teammate as reviewer, and merge once
   they've looked at it. (Or, if your team agreed to work on `main`, merge locally and push.)

## B. Nobody has a repo yet
1. github.com → **New repository** → name e.g. `cms-project` → leave "Add README" **unchecked** → Create.
2. In the unzipped `cms-audio-params` folder:
```
git init -b main
git add .
git commit -m "Queue library and header toggle framing, with tests"
git remote add origin https://github.com/<you>/cms-project.git
git push -u origin main
```
3. Repo → **Settings → Collaborators → Add people** → add Melvince and David by GitHub username.

## Authentication
GitHub no longer accepts your account password for pushes. Easiest options:
- Install **GitHub Desktop** or **Git for Windows** (includes Git Credential Manager: a browser sign-in pops up on first push), or
- `gh auth login` if you use the GitHub CLI.

## Keeping in sync afterwards
```
git pull                                  # before you start work
git add <files> && git commit -m "..." && git push
```
Commit often with messages that say what changed. Your commit history also backs up your log book.
