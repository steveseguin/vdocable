# VDO Cable mixer review

December 2026. This comparison uses product documentation and individual public requests. The project's issue tracker had no matching user reports when reviewed. The examples below show concrete workflows. They cannot establish how common each request is.

| User need | Evidence | Decision for VDO Cable |
| --- | --- | --- |
| Change what viewers hear while leaving local playback alone | A [VDO.Ninja guest](https://www.reddit.com/r/VDONinja/comments/1odoahp/) wanted separate program audio and voice. An [OBS user](https://obsproject.com/forum/threads/we-have-a-volume-mixer-for-desktop-and-mic-would-be-great-to-see-this-expanded-to-each-application.77702/) wanted individual app volume control. [Loopback](https://www.rogueamoeba.com/loopback/) has individual source and monitoring levels. | Apply gain, mute and mono to each captured stream independently. Keep Windows playback unchanged. |
| Silence everything quickly, then restore the same mix | An [OBS forum discussion](https://obsproject.com/forum/threads/where%C2%B4s-the-mute-all-key.109350/) describes how toggling several sources together can unmute a private channel. [Wave Link users](https://www.reddit.com/r/elgato/comments/1t25iss/wave_link_hotkey_manager_new_tool/) built a separate keyboard shortcut tool. | A mute-only shortcut overrides individual mute choices. Restoring the mix requires a distinct action. System-wide registration is optional. |
| Find a missing channel or a clipped signal | The [OBS mixer](https://obsproject.com/kb/audio-mixer-guide) includes decibel controls and mono conversion. [Wave Link for Windows](https://help.elgato.com/hc/en-us/articles/44408325264017-Elgato-Wave-Link-3-0-0-Windows-Release-Notes) addressed misleading activity on muted outputs. | Meter the processed signal and report source activity separately during mute. Keep mixer settings available in a compact view. |
| Tell a source problem from a network problem | [SonoBus](https://sonobus.net/sonobus_userguide.html) exposes peer latency and send quality. [VDO.Ninja](https://docs.vdo.ninja/advanced-settings/audio-parameters/audiobitrate) describes different Opus bitrates for voice and higher-fidelity content. | Offer 64–320 kbps per viewer and show recent loss and round-trip time. A viewer without feedback has unknown network quality. |

## Interpreting the readings

The audio track uses [RTCP report blocks](https://www.rfc-editor.org/rfc/rfc3550#section-6.4.1). Only a report for the route's audio source counts. Reports expire after ten seconds. Each metric shows its highest reported value across viewers, so the two values can come from different people. The amber highlight at 2% loss or 300 ms round-trip time is an attention cue. Round-trip time measures the network path and cannot measure the delay a listener hears.

## Switching shows

Named presets now separate two workflows. Loading a setup replaces stopped routes and lets the operator confirm a replacement process. Applying levels to matching routes keeps viewers and existing mutes in place. The next useful comparison is a rehearsal with two shows, tracking setup time, missed source changes and how often users need a different mix while live.

Local monitoring and physical microphone inputs would also need device selection and feedback prevention, particularly when OBS already monitors the same application.
