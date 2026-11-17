'use strict';
const api = window.libraryApi || ((operation, args = {}) =>
  window.webkit.messageHandlers.library.postMessage({ version: 1, operation, arguments: args }));
const run = window.libraryRun || ((fn) => async () => { try { await fn(); } catch (e) { window.libraryNotice?.(String(e), true); } });
const $ = (id) => document.getElementById(id);

let lastImportedIds = [];

function importTarget() {
  return window.getLibraryImportTarget ? window.getLibraryImportTarget() : { type: 'library', id: 'recent', recordingId: '' };
}

window.imagePasteContext = () => ({
  target: importTarget(),
  stripMetadata: !!$('stripImageMetadata')?.checked,
});

window.imageImportFinished = async (result, error) => {
  if (error) {
    window.libraryNotice?.(error, true);
    return;
  }
  if (result?.cancelled) return;
  const imported = result.images || [];
  const errors = result.errors || [];
  lastImportedIds = imported.map((img) => img.id);
  if (imported.length && window.refreshLibraryGrid) await window.refreshLibraryGrid();
  const message = `Added ${imported.length} image${imported.length === 1 ? '' : 's'}.${errors.length ? ' ' + errors.join('\n') : ''}`;
  if (imported.length) {
    window.libraryToast?.(message, async () => {
      for (const id of lastImportedIds) {
        try {
          const image = (await api('getImage', { id })).image;
          await api('deleteImage', { id, revision: image.revision, confirmed: true });
        } catch (_) {}
      }
      lastImportedIds = [];
      if (window.refreshLibraryGrid) await window.refreshLibraryGrid();
    });
    if (imported.length === 1 && window.openImageEditor) await window.openImageEditor(imported[0].id);
    else if (imported.length > 1 && window.openImageBoard) await window.openImageBoard(imported.map((i) => i.id));
  } else if (errors.length) {
    window.libraryNotice?.(message, true);
  }
};

async function importImages(operation) {
  const args = window.imagePasteContext();
  window.libraryNotice?.(operation === 'captureScreenshot' ? 'Choose a source for one screenshot…' : 'Importing image…');
  try {
    await window.imageImportFinished(await api(operation, args), '');
  } catch (e) {
    window.libraryNotice?.(String(e), true);
  }
}

window.__imageFlush = async () => {};
window.resetImageLibrary = () => { lastImportedIds = []; };
window.applyImageLaunchContext = async (ctx) => {
  if (ctx?.attachmentContext?.id && window.openImageEditor && ctx.attachmentContext.type !== 'recording') {
    // Marker/idea launches still open through the recording editor when a recording id is present.
  }
  if (ctx?.visualId && window.openImageEditor) await window.openImageEditor(ctx.visualId, ctx.recordingId);
};

$('pasteImage')?.addEventListener('click', run(() => importImages('pasteImage')));
$('addImage')?.addEventListener('click', run(() => importImages('addImages')));
$('captureImage')?.addEventListener('click', run(() => importImages('captureScreenshot')));
$('capturePrivacy')?.addEventListener('click', run(() => api('screenPrivacySettings')));

document.addEventListener('paste', (event) => {
  if ([...event.clipboardData?.items || []].some((i) => i.type.startsWith('image/'))) {
    event.preventDefault();
    run(() => importImages('pasteImage'))();
  }
});

const browser = $('libraryBrowser');
if (browser) {
  browser.addEventListener('dragover', (e) => {
    e.preventDefault();
    browser.classList.add('drop-target');
  });
  browser.addEventListener('dragleave', () => browser.classList.remove('drop-target'));
  browser.addEventListener('drop', (e) => {
    e.preventDefault();
    browser.classList.remove('drop-target');
  });
}
