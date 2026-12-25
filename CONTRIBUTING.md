# Contributing to WuwaTFR

## Commit signatures

Sign every commit in your pull request, including any follow-up commits.
The `main` branch requires verified signatures. A signed merge commit cannot
cover unsigned commits in your branch.

1. [Set up commit signing on GitHub](https://docs.github.com/en/authentication/managing-commit-signature-verification).
2. Use `git commit -S` to sign each commit. The lowercase `-s` flag only adds
   a `Signed-off-by` line.
3. After pushing, check that GitHub shows **Verified** next to each commit
   before requesting review.

If you rebase or amend commits, sign the rewritten commits and check their
signatures again. You can update an existing pull request by pushing to the
same branch.
