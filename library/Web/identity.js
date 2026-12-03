'use strict';
// Same rule as src/RecordingId.h: a query is an ID only when the trimmed text is one UUID.
const RECORDING_ID = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i;

function trimRecordingQuery(value) {
  return String(value || '').trim();
}

function isRecordingId(value) {
  return RECORDING_ID.test(trimRecordingQuery(value));
}

function recordingIdFromQuery(value) {
  const text = trimRecordingQuery(value);
  return isRecordingId(text) ? text.toLowerCase() : '';
}

window.trimRecordingQuery = trimRecordingQuery;
window.isRecordingId = isRecordingId;
window.recordingIdFromQuery = recordingIdFromQuery;
