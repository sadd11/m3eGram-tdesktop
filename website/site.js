const demo = document.querySelector('#demo');
const glassToggle = document.querySelector('#glass-toggle');

glassToggle.addEventListener('click', () => {
  const active = glassToggle.getAttribute('aria-checked') !== 'true';
  glassToggle.setAttribute('aria-checked', String(active));
  demo.dataset.glass = active ? 'on' : 'off';
});

for (const input of demo.querySelectorAll('input[name="palette"]')) {
  input.addEventListener('change', () => {
    if (input.checked) {
      demo.dataset.palette = input.value;
    }
  });
}

const repository = 'wafuv/m3eGram-tdesktop';

async function updateBuildLink(link) {
  const workflow = link.dataset.workflow;
  const api = 'https://api.github.com/repos/' + repository;
  try {
    const runs = await fetch(api + '/actions/workflows/' + workflow
      + '/runs?branch=main&status=success&per_page=5');
    if (!runs.ok) {
      return;
    }
    const { workflow_runs: completed } = await runs.json();
    for (const run of completed) {
      const result = await fetch(api + '/actions/runs/' + run.id + '/artifacts');
      if (!result.ok) {
        return;
      }
      const { artifacts } = await result.json();
      if (artifacts.some(artifact => !artifact.expired)) {
        link.href = 'https://github.com/' + repository + '/actions/runs/' + run.id;
        return;
      }
    }
  } catch {
    // Keep the link to the full workflow history when the API is unavailable.
  }
}

for (const link of document.querySelectorAll('[data-workflow]')) {
  updateBuildLink(link);
}
