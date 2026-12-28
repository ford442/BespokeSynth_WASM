# Maintainer scripts

| Script | What it does |
|--------|--------------|
| `deploy.py` | Uploads `dist/` to the project's web host. Needs `DEPLOY_TOKEN` in the environment. The **Publish** workflow runs it; see the [deployment guide](../../docs/DEPLOYMENT_GUIDE.md#publishing-the-projects-site) |
| `git.sh` | Shortcut for a throwaway environment: `git add .`, commit everything with the message given (default `codespace`) and push the current branch. It stages every untracked file and skips review, so don't use it for a pull request |
