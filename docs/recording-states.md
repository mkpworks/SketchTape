# Recording interface states

The editor shows playback controls whenever capture is disarmed or paused.
The red Record button stays visible and its tooltip identifies the current
action. New Recording finalizes the previous tape and starts a new one in the
selected Follow Transport or Free Record mode.

| Recording state | Indicator | Action |
| --- | --- | --- |
| Follow · Disarmed | Outlined red | Arm |
| Follow · Armed / Waiting | Flashing red | Disarm |
| Follow · Recording | Solid red | Disarm |
| Free · Paused | Outlined red | Record (resume current tape) |
| Free · Waiting for audio | Flashing red | Pause |
| Free · Recording | Solid red | Pause |
| Recording error | Outlined red, error label and details | Retry recording or start new tape |

Follow remains armed between transport runs. The engine reports Waiting when
callbacks lapse, or buffers cannot be captured, so the UI must not claim active
capture in that state. Follow's waiting label intentionally covers both host
transport pauses and unavailable audio callbacks. Free Record also requires host
audio callbacks even though it does not follow the transport's play state.

Both capture modes, Record, the input meter, MARK NOW, and New Recording
stay available on the tape view. Mode choices are locked while capture is engaged.
When capture is disarmed or paused, preview navigation, play/pause/stop, loop and
level appear automatically. Waiting flashes roughly every 600 ms and capture
shows a solid red icon.

The state-mapping test covers each engine status and capture mode. Processor
tests cover the default playback controls and the Record button's transition
from engaged to disarmed. Logic host checks cover transport changes, Free Record
pause/resume, Settings and New Recording.
