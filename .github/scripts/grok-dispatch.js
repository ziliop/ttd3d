/**
 * Real Grok feature dispatch used by the workflow.
 * Accepts mocked github/core/context/env so Node tests can exercise it directly.
 */

const DEFAULT_BASE = 'feature/native-multiplayer-hosting';
const MARKER = '<!-- grok-feature-dispatch -->';

async function dispatchGrokFeature({ github, core, context, env }) {
  const { owner, repo } = context.repo;
  const issue_number = context.issue.number;
  const configured = (env.GROK_BASE_BRANCH || '').trim();
  const baseBranch = configured || DEFAULT_BASE;

  let baseSha;
  try {
    const baseRef = await github.rest.git.getRef({
      owner,
      repo,
      ref: `heads/${baseBranch}`,
    });
    baseSha = baseRef.data.object.sha;
  } catch (error) {
    core.setFailed(
      `Configured Grok base branch '${baseBranch}' could not be resolved ` +
      `(GROK_BASE_BRANCH=${configured || '(unset, using default)'}). ` +
      `Refusing to dispatch; will not fall back to main. ` +
      `Error: ${error.message || error}`
    );
    return { ok: false, reason: 'base-unresolved' };
  }

  const comments = await github.paginate(github.rest.issues.listComments, {
    owner,
    repo,
    issue_number,
    per_page: 100,
  });

  if (comments.some((comment) => comment.body?.includes(MARKER))) {
    core.info(`Issue #${issue_number} has already been dispatched.`);
    return { ok: true, reason: 'duplicate' };
  }

  const slug = (context.payload.issue.title || '')
    .toLowerCase()
    .replace(/^\[feature\]\s*/, '')
    .replace(/[^a-z0-9]+/g, '-')
    .replace(/^-+|-+$/g, '')
    .slice(0, 48)
    .replace(/-+$/g, '') || 'work';
  const branchName = `feature/issue-${issue_number}-${slug}`;

  let branchSha = baseSha;
  let created = false;
  try {
    const existing = await github.rest.git.getRef({ owner, repo, ref: `heads/${branchName}` });
    branchSha = existing.data.object.sha;
    core.info(`Reusing existing feature branch ${branchName} at ${branchSha.slice(0, 12)}.`);
  } catch (error) {
    if (error.status !== 404) throw error;
    await github.rest.git.createRef({
      owner,
      repo,
      ref: `refs/heads/${branchName}`,
      sha: baseSha,
    });
    created = true;
    core.info(`Created ${branchName} from ${baseBranch} at ${baseSha.slice(0, 12)}.`);
  }

  const branchNote = created
    ? `Created from configured base \`${baseBranch}\` at \`${baseSha.slice(0, 12)}\`.`
    : `Reusing the existing branch at \`${branchSha.slice(0, 12)}\`.`;

  const body = [
    MARKER,
    '@grok @Build Please implement this feature as the Grok Build cloud agent.',
    '',
    `Feature branch: \`${branchName}\`. ${branchNote} Use this exact branch; do not create another branch.`,
    '',
    'Read the complete issue and repository guidance. Implement the stated acceptance criteria on the prepared branch, keep changes within the issue scope, and do not include NewGRF replacement assets. Run the relevant focused tests and `git diff --check`, then open a pull request targeting `' + baseBranch + '` with `Closes #' + issue_number + '`. Leave the PR open for Codex review; do not merge it. In the PR, summarize files changed, test results, and limitations.',
  ].join('\n');

  await github.rest.issues.createComment({ owner, repo, issue_number, body });
  core.info(`Dispatched issue #${issue_number} to Grok Build (base=${baseBranch}).`);
  return { ok: true, reason: created ? 'created' : 'reused', branchName, baseBranch, baseSha };
}

module.exports = { dispatchGrokFeature, DEFAULT_BASE, MARKER };
