(function() {
let fadeTimeout;
// Resolves the fade step waiting on fadeTimeout. A cancelled fade must still settle,
// or whoever awaited the first stop() would wait forever.
let fadeSettle = null;
function fade(instance, elem, startingVolume) {
    instance._isFadingOut = true;

    // Need to record the starting volume on each pass rather than querying elem.volume
    // This is due to iOS safari not allowing volume changes and always returning the system volume value
    const newVolume = Math.max(0, startingVolume - 15);
    console.debug('fading volume to ' + newVolume);
    api.player.setVolume(newVolume);

    if (newVolume <= 0) {
        instance._isFadingOut = false;
        return Promise.resolve();
    }

    return new Promise(function (resolve, reject) {
        cancelFadeTimeout();
        fadeSettle = resolve;
        fadeTimeout = setTimeout(function () {
            fadeTimeout = null;
            fadeSettle = null;
            fade(instance, null, newVolume).then(resolve, reject);
        }, 100);
    });
}

function cancelFadeTimeout() {
    const timeout = fadeTimeout;
    if (timeout) {
        clearTimeout(timeout);
        fadeTimeout = null;
    }
    const settle = fadeSettle;
    fadeSettle = null;
    if (settle) {
        settle();
    }
}

function clampVolume(val) {
    return Math.min(100, Math.max(0, Math.round(val)));
}

class mpvAudioPlayer {
    constructor({ events, appHost, appSettings, toast }) {
        const self = this;

        self.events = events;
        self.appHost = appHost;
        self.appSettings = appSettings;

        self.name = 'MPV Audio Player';
        self.type = 'mediaplayer';
        self.id = 'mpvaudioplayer';
        self.syncPlayWrapAs = 'htmlaudioplayer';
        self.useServerPlaybackInfoForAudio = true;

        self._duration = undefined;
        self._currentTime = undefined;
        self._paused = false;
        self._waiting = false;
        self._volume = clampVolume(self.getSavedVolume() * 100);
        self._playRate = 1;
        self._fadeToken = 0;
        self._hasConnection = false;
        self._bufferedRanges = [];

        self.play = (options) => {
            // A fade-out from an earlier stop() must not pause or destroy the new track.
            self._fadeToken++;
            cancelFadeTimeout();
            self._isFadingOut = false;
            self._started = false;
            self._timeUpdated = false;
            self._waiting = false;
            self._currentTime = null;
            self._duration = undefined;
            self._bufferedRanges = [];

            const player = window.api.player;
            if (!self._hasConnection) {
                self._hasConnection = true;
                player.playing.connect(onPlaying);
                player.positionUpdate.connect(onTimeUpdate);
                player.finished.connect(onEnded);
                player.updateDuration.connect(onDuration);
                player.error.connect(onError);
                player.paused.connect(onPause);
                player.buffering.connect(onWaiting);
                player.bufferedRangesUpdated.connect(onBufferedRangesUpdated);
            }

            return setCurrentSrc(options);
        };

        function setCurrentSrc(options) {
            return new Promise((resolve) => {
                const val = options.url;
                self._currentSrc = val;
                console.debug('playing url: ' + val);

                // Convert to seconds
                const ms = (options.playerStartPositionTicks || 0) / 10000;
                self._currentPlayOptions = options;

                window.api.player.load(val,
                    { startMilliseconds: ms, autoplay: true },
                    {type: 'music', headers: {'User-Agent': jmpInfo.userAgent}, metadata: options.item,
                        media: {}, serverAddress: window.jmpPlaybackServerAddress(options.item)},
                    '#1',
                    '',
                    resolve);
            });
        }

        self.onEndedInternal = () => {
            const stopInfo = {
                src: self._currentSrc
            };

            self.events.trigger(self, 'stopped', [stopInfo]);

            self._currentTime = null;
            self._currentSrc = null;
            self._currentPlayOptions = null;
        };

        self.stop = (destroyPlayer) => {
            cancelFadeTimeout();

            const src = self._currentSrc;

            if (src) {
                if (!destroyPlayer) {
                    self.pause();
                    self.onEndedInternal();
                    return Promise.resolve();
                }

                const originalVolume = self._volume;
                // A later stop() or play() supersedes this fade; then it only settles.
                const fadeToken = ++self._fadeToken;

                return fade(self, null, self._volume).then(function () {
                    if (fadeToken !== self._fadeToken) {
                        return;
                    }
                    self.pause();
                    self.setVolume(originalVolume, false);

                    self.onEndedInternal();
                    self.destroy();
                });
            }
            return Promise.resolve();
        };

        self.destroy = () => {
            window.api.player.stop();

            const player = window.api.player;
            self._hasConnection = false;
            self._waiting = false;
            player.playing.disconnect(onPlaying);
            player.positionUpdate.disconnect(onTimeUpdate);
            player.finished.disconnect(onEnded);
            self._duration = undefined;
            player.updateDuration.disconnect(onDuration);
            player.error.disconnect(onError);
            player.paused.disconnect(onPause);
            player.buffering.disconnect(onWaiting);
            player.bufferedRangesUpdated.disconnect(onBufferedRangesUpdated);
            self._bufferedRanges = [];
        };

        function onDuration(duration) {
            self._duration = duration;
        }

        function onEnded() {
            self.onEndedInternal();
        }

        function onTimeUpdate(time) {
            // Don't trigger events after user stop
            if (!self._isFadingOut) {
                self._currentTime = time;
                self.events.trigger(self, 'timeupdate');
            }
        }

        function onPlaying() {
            if (!self._started) {
                self._started = true;

                const volume = clampVolume(self.getSavedVolume() * 100);
                self.setVolume(volume, volume != self._volume);

                // mpv keeps the speed across pause and resume, so set it once.
                self.setPlaybackRate(self.getPlaybackRate());
            }

            self._waiting = false;

            if (self._paused) {
                self._paused = false;
                self.events.trigger(self, 'unpause');
            }

            self.events.trigger(self, 'playing');
        }

        function onPause() {
            self._waiting = false;
            self._paused = true;
            self.events.trigger(self, 'pause');
        }

        function onWaiting() {
            if (!self._waiting) {
                self._waiting = true;
                self.events.trigger(self, 'waiting');
            }
        }

        function onBufferedRangesUpdated(ranges) {
            self._bufferedRanges = ranges;
        }

        function onError(error) {
            console.error(`media error: ${error}`);
            toast(`media error: ${error}`);

            self.events.trigger(self, 'error', [
                {
                    type: 'mediadecodeerror'
                }
            ]);
        }
    }

    getSavedVolume() {
        return this.appSettings.get('volume') || 1;
    }

    currentSrc() {
        return this._currentSrc;
    }

    canPlayMediaType(mediaType) {
        return (mediaType || '').toLowerCase() === 'audio';
    }

    getDeviceProfile(item, options) {
        if (this.appHost.getDeviceProfile) {
            return this.appHost.getDeviceProfile(item, options);
        }

        return {};
    }

    currentTime(val) {
        if (val != null) {
            window.api.player.seekTo(val);
            return;
        }

        return this._currentTime;
    }

    currentTimeAsync() {
        return new Promise((resolve) => {
            window.api.player.getPosition(resolve);
        });
    }

    duration() {
        if (this._duration) {
            return this._duration;
        }

        return null;
    }

    seekable() {
        return Boolean(this._duration);
    }

    getBufferedRanges() {
        return this._bufferedRanges;
    }

    pause() {
        window.api.player.pause();
    }

    // This is a retry after error
    resume() {
        this._paused = false;
        window.api.player.play();
    }

    unpause() {
        window.api.player.play();
    }

    paused() {
        return this._paused;
    }

    setPlaybackRate(value) {
        this._playRate = value;
        // The app answers with playbackRateChanged; the input plugin reports it from there.
        window.api.player.setPlaybackRate(value * 1000);
    }

    getPlaybackRate() {
        return this._playRate;
    }

    getSupportedPlaybackRates() {
        return [{
            name: '0.5x',
            id: 0.5
        }, {
            name: '0.75x',
            id: 0.75
        }, {
            name: '1x',
            id: 1.0
        }, {
            name: '1.25x',
            id: 1.25
        }, {
            name: '1.5x',
            id: 1.5
        }, {
            name: '1.75x',
            id: 1.75
        }, {
            name: '2x',
            id: 2.0
        }];
    }

    saveVolume(value) {
        if (value) {
            this.appSettings.set('volume', value);
        }
    }

    setVolume(val, save = true) {
        val = Number(val);
        if (!isNaN(val)) {
            val = clampVolume(val);
            this._volume = val;
            if (save) {
                // Like Jellyfin Web, 0 is not saved (saveVolume ignores it), so the next
                // track starts at the last audible volume instead of 100%.
                this.saveVolume(val / 100);
                this.events.trigger(this, 'volumechange');
            }
            window.api.player.setVolume(val);
        }
    }

    getVolume() {
        return clampVolume(this._volume ?? 100);
    }

    volumeUp() {
        this.setVolume(Math.min(this.getVolume() + 2, 100));
    }

    volumeDown() {
        this.setVolume(Math.max(this.getVolume() - 2, 0));
    }

    setMute(mute, triggerEvent = true) {
        this._muted = mute;
        window.api.player.setMuted(mute);
        if (triggerEvent) {
            this.events.trigger(this, 'volumechange');
        }
    }

    isMuted() {
        return this._muted;
    }

    supports(feature) {
        if (!supportedFeatures) {
            supportedFeatures = getSupportedFeatures();
        }

        return supportedFeatures.indexOf(feature) !== -1;
    }
}

let supportedFeatures;

function getSupportedFeatures() {
    return ['PlaybackRate'];
}

window._mpvAudioPlayer = mpvAudioPlayer;
})();
