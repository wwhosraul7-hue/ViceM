'use strict';
const garage = document.querySelector('main');
window.addEventListener('message', ({ data }) => {
  if (data?.type !== 'garage:show') return;
  document.getElementById('car').textContent = data.car;
  garage.hidden = false;
});
document.getElementById('close').addEventListener('click', async () => {
  const response = await fetch('https://' + GetParentResourceName() + '/close', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ action: 'close' }),
  });
  if (response.ok && (await response.json()).ok) garage.hidden = true;
});
