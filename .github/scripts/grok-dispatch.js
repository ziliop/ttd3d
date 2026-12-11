/**
 * Pure helpers for Grok feature dispatch.
 * No external dependencies; usable from the workflow and from Node tests.
 */

const DEFAULT_BASE = 'feature/native-multiplayer-hosting';

function resolveBaseBranch(vars) {
  const raw = (vars && vars.GROK_BASE_BRANCH) || '';
  const name = String(raw).trim();
  return name || DEFAULT_BASE;
}

function buildDispatchInstructions({ issueNumber, branchName, baseBranch, baseSha, created, existingSha }) {
  const shortBase = (baseSha || '').slice(0, 12);
  const shortExisting = (existingSha || '').slice(0, 12);
  const branchNote = created
    ? `Created from configured base \`${baseBranch}\` at \`${shortBase}\`.`
    : `Reusing the existing branch at \`${shortExisting}\`.`;
  return [
    `Feature branch: \`${branchName}\`. ${branchNote} Use this exact branch; do not create another branch.`,
    '',
    `Read the complete issue and repository guidance. Implement the stated acceptance criteria on the prepared branch, keep changes within the issue scope, and do not include NewGRF replacement assets. Run the relevant focused tests and \`git diff --check\`, then open a pull request targeting \`${baseBranch}\` with \`Closes #${issueNumber}\`. Leave the PR open for Codex review; do not merge it. In the PR, summarize files changed, test results, and limitations.`,
  ].join('\n');
}

function shouldSuppressDuplicate(comments, marker) {
  return Array.isArray(comments) && comments.some((c) => c && c.body && c.body.includes(marker));
}

module.exports = {
  DEFAULT_BASE,
  resolveBaseBranch,
  buildDispatchInstructions,
  shouldSuppressDuplicate,
};
