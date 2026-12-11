(function() {
const remap = {
    "play_pause": "playpause",
    "seek_forward": "fastforward",
    "seek_backward": "rewind",
    "host:fullscreen": "togglefullscreen",
    "cycle_audio": "changeaudiotrack",
    "cycle_subtitles": "changesubtitletrack",
    "increase_volume": "volumeup",
    "decrease_volume": "volumedown",
    "step_backward": "previouschapter",
    "step_forward": "nextchapter",
    "enter": "select",
}

class inputPlugin {
    constructor({ inputManager, playbackManager }) {
        this.name = 'Input Plugin';
        this.type = 'input';
        this.id = 'inputPlugin';

        this.durationCheckInterval = null;
        this.positionUpdateInterval = null;
        this.attachedPlayer = null;
        this.playerHandlers = [];
        this.managerHandlers = [];
        this.onPlaybackStart = null;

        (async () => {
            const api = await window.apiPromise;

            api.input.hostInput.connect((actions) => {
                actions.forEach(action => {
                    if (action === 'shuffle') {
                        playbackManager.setQueueShuffleMode('Shuffle');
                    } else if (action === 'sorted') {
                        playbackManager.setQueueShuffleMode('Sorted');
                    } else if (action === 'previous') {
                        const currentPlayer = playbackManager._currentPlayer;
                        if (currentPlayer && playbackManager.isPlayingAudio(currentPlayer)) {
                            const currentTime = playbackManager.currentTime(currentPlayer);
                            const currentIndex = playbackManager.getCurrentPlaylistIndex(currentPlayer);

                            if (currentTime >= 5 * 1000 || currentIndex <= 0) {
                                playbackManager.seekPercent(0, currentPlayer);
                            } else {
                                playbackManager.previousTrack(currentPlayer);
                            }
                        } else if (currentPlayer) {
                            playbackManager.previousTrack(currentPlayer);
                        }
                    } else {
                        if (remap.hasOwnProperty(action)) {
                            action = remap[action];
                        }
                        inputManager.handleCommand(action, {});
                    }
                });
            });

            const updateQueueState = function() {
                try {
                    if (!api || !api.player) {
                        return;
                    }

                    const playlist = playbackManager._playQueueManager?.getPlaylist();
                    if (!playlist || !Array.isArray(playlist)) {
                        return;
                    }

                    const currentIndex = playbackManager._playQueueManager?.getCurrentPlaylistIndex();
                    if (currentIndex === undefined || currentIndex === null || currentIndex < 0) {
                        return;
                    }

                    const canNext = currentIndex < playlist.length - 1;

                    const state = playbackManager.getPlayerState();
                    const isMusic = state?.NowPlayingItem?.MediaType === 'Audio';
                    const canPrevious = isMusic ? true : currentIndex > 0;

                    api.player.notifyQueueChange(canNext, canPrevious);
                } catch (e) {
                    console.error('PlayerMedia: Error in updateQueueState:', e);
                }
            };

            let globalListenersAttached = false;
            let lastReportedPosition = 0;

            if (!globalListenersAttached) {
                let lastFullscreenState = window.jmpInfo.settings.main.fullscreen;
                window.jmpInfo.settingsUpdate.push(function(section) {
                    if (section === 'main') {
                        const currentFullscreenState = window.jmpInfo.settings.main.fullscreen;
                        if (currentFullscreenState !== lastFullscreenState) {
                            lastFullscreenState = currentFullscreenState;
                            const currentPlayer = playbackManager._currentPlayer;
                            if (currentPlayer) {
                                window.Events.trigger(currentPlayer, 'fullscreenchange');
                            }
                        }
                    }
                });

                if (window.api && window.api.player) {
                    window.api.player.playbackRateChanged.connect(function(rate) {
                        const currentPlayer = playbackManager._currentPlayer;

                        if (currentPlayer && currentPlayer._playRate !== undefined) {
                            currentPlayer._playRate = rate;
                        }

                        if (window.Events && currentPlayer) {
                            window.Events.trigger(currentPlayer, 'ratechange');
                        }
                    });
                } else {
                    console.log('SystemMedia: Cannot attach playbackRateChanged listener - api:', !!window.api, 'player:', !!window.api?.player);
                }

                if (window.api && window.api.input) {
                    window.api.input.volumeChanged.connect(function(volume) {
                        const currentPlayer = playbackManager._currentPlayer;
                        if (currentPlayer && typeof currentPlayer.setVolume === 'function') {
                            currentPlayer.setVolume(volume);
                        }
                    });

                    window.api.input.rateChanged.connect(function(rate) {
                        const currentPlayer = playbackManager._currentPlayer;
                        if (currentPlayer && typeof currentPlayer.setPlaybackRate === 'function') {
                            currentPlayer.setPlaybackRate(rate);
                        }
                    });

                    // WORKAROUND: MPRIS spec has no "Buffering" playback state
                    // During seek buffering, we set Rate to 0.0 to stop MPRIS clients from
                    // auto-incrementing position. Once buffering completes, we restore Rate to 1.0.

                    window.api.input.positionSeek.connect(function(positionMs) {
                        const currentPlayer = playbackManager._currentPlayer;
                        if (currentPlayer) {
                            const duration = playbackManager.duration();
                            if (duration) {
                                const percent = (positionMs * 10000) / duration * 100;
                                playbackManager.seekPercent(percent, currentPlayer);
                            }
                        }

                        api.player.notifyPosition(Math.floor(positionMs));
                        lastReportedPosition = positionMs;

                        api.player.notifyRateChange(0.0);
                    });
                }

                const onManager = (name, handler) => {
                    this.managerHandlers.push([name, handler]);
                    window.Events.on(playbackManager, name, handler);
                };
                onManager('playlistitemremove', updateQueueState);
                onManager('playlistitemadd', updateQueueState);
                onManager('playlistitemchange', updateQueueState);

                onManager('playbackstop', function(e, playbackStopInfo) {
                    updateQueueState();

                    const isNavigating = !!(playbackStopInfo && playbackStopInfo.nextMediaType);
                    api.player.notifyPlaybackStop(isNavigating);
                });

                globalListenersAttached = true;
            }

            this.onPlaybackStart = (e, player) => {
                if (!player) return;

                const state = playbackManager.getPlayerState();
                const item = state?.NowPlayingItem;
                if (item?.Id) {
                    try {
                        api.player.notifyMetadata(item);

                        const initialPos = playbackManager.currentTime();
                        if (initialPos !== undefined && initialPos !== null) {
                            api.player.notifyPosition(Math.floor(initialPos));
                            lastReportedPosition = initialPos;
                        }

                        if (typeof player.getVolume === 'function') {
                            const volume = player.getVolume();
                            api.player.notifyVolumeChange(volume / 100.0);
                        }
                    } catch (err) {
                        console.error('PlayerMedia: failed to update media metadata', err);
                    }
                }

                let lastDuration = 0;
                const checkDuration = function() {
                    const duration = playbackManager.duration();
                    if (duration && duration !== lastDuration) {
                        lastDuration = duration;
                        const durationMs = Math.floor(duration / 10000);
                        api.player.notifyDurationChange(durationMs);
                    }
                };

                if (player !== this.attachedPlayer) {
                    this.detachPlayer();

                    this.attachedPlayer = player;
                    // Jellyfin Web's Events.off removes nothing without the handler, so
                    // keep each one to remove it again when the player changes.
                    const on = (name, handler) => {
                        this.playerHandlers.push([name, handler]);
                        window.Events.on(player, name, handler);
                    };

                    on('shufflequeuemodechange', () => {
                        const mode = playbackManager.getQueueShuffleMode();
                        const enabled = (mode === 'Shuffle');
                        api.player.notifyShuffleChange(enabled);
                    });

                    on('repeatmodechange', () => {
                        const mode = playbackManager.getRepeatMode();
                        api.player.notifyRepeatChange(mode);
                    });

                    on('playing', () => {
                        api.player.notifyPlaybackState('Playing');

                        updateQueueState();

                        // The player already reported its rate (setPlaybackRate on start);
                        // resuming must not reset it to normal speed.
                        const rate = typeof player.getPlaybackRate === 'function'
                            ? Number(player.getPlaybackRate()) : NaN;
                        api.player.notifyRateChange(rate > 0 ? rate : 1.0);

                        if (this.durationCheckInterval) {
                            clearInterval(this.durationCheckInterval);
                        }
                        checkDuration();
                        this.durationCheckInterval = setInterval(checkDuration, 1000);

                        const initialPos = playbackManager.currentTime();
                        if (initialPos !== undefined && initialPos !== null) {
                            api.player.notifyPosition(Math.floor(initialPos));
                        }

                        if (this.positionUpdateInterval) {
                            clearInterval(this.positionUpdateInterval);
                        }
                        this.positionUpdateInterval = setInterval(() => {
                            const positionMs = playbackManager.currentTime();
                            if (positionMs !== undefined && positionMs !== null) {
                                const positionDiff = Math.abs(positionMs - lastReportedPosition);
                                if (lastReportedPosition > 0 && positionDiff > 2000) {
                                    api.player.notifyRateChange(0.0);
                                    api.player.notifySeek(Math.floor(positionMs));
                                } else {
                                    api.player.notifyPosition(Math.floor(positionMs));
                                }
                                lastReportedPosition = positionMs;
                            }
                        }, 500);
                    });

                    on('pause', () => {
                        api.player.notifyPlaybackState('Paused');
                        api.player.notifyRateChange(0.0);

                        if (this.durationCheckInterval) {
                            clearInterval(this.durationCheckInterval);
                            this.durationCheckInterval = null;
                        }
                        // The position doesn't move while paused; 'playing' restarts this.
                        if (this.positionUpdateInterval) {
                            clearInterval(this.positionUpdateInterval);
                            this.positionUpdateInterval = null;
                        }

                        const currentPos = playbackManager.currentTime();
                        if (currentPos !== undefined && currentPos !== null) {
                            lastReportedPosition = currentPos;
                        }
                    });

                    on('playbackstop', () => {
                        if (this.durationCheckInterval) {
                            clearInterval(this.durationCheckInterval);
                            this.durationCheckInterval = null;
                        }

                        if (this.positionUpdateInterval) {
                            clearInterval(this.positionUpdateInterval);
                            this.positionUpdateInterval = null;
                        }

                        lastDuration = 0;
                        lastReportedPosition = 0;
                    });

                    on('volumechange', () => {
                        if (player && typeof player.getVolume === 'function') {
                            const volume = player.getVolume();
                            api.player.notifyVolumeChange(volume / 100.0);
                        }
                    });

                    on('ratechange', () => {
                        if (player && typeof player.getPlaybackRate === 'function') {
                            const rate = player.getPlaybackRate();
                            api.player.notifyRateChange(rate);
                        }
                    });

                    on('timeupdate', () => {
                        const positionMs = playbackManager.currentTime();
                        if (positionMs !== undefined && positionMs !== null) {
                            const positionDiff = Math.abs(positionMs - lastReportedPosition);
                            if (lastReportedPosition > 0 && positionDiff > 2000) {
                                // Player-initiated seek - set rate to 0 during buffering
                                api.player.notifyRateChange(0.0);
                                api.player.notifySeek(Math.floor(positionMs));
                            } else if (positionDiff > 100) {
                                api.player.notifyPosition(Math.floor(positionMs));
                            }
                            lastReportedPosition = positionMs;
                        }
                    });
                }
            };
            window.Events.on(playbackManager, 'playbackstart', this.onPlaybackStart);

            api.system.hello("jmpInputPlugin");
        })();
    }

    detachPlayer() {
        if (this.attachedPlayer) {
            for (const [name, handler] of this.playerHandlers) {
                window.Events.off(this.attachedPlayer, name, handler);
            }
        }
        this.playerHandlers = [];
        this.attachedPlayer = null;
    }

    destroy() {
        if (this.durationCheckInterval) {
            clearInterval(this.durationCheckInterval);
            this.durationCheckInterval = null;
        }

        if (this.positionUpdateInterval) {
            clearInterval(this.positionUpdateInterval);
            this.positionUpdateInterval = null;
        }

        this.detachPlayer();

        if (window.playbackManager) {
            for (const [name, handler] of this.managerHandlers) {
                window.Events.off(window.playbackManager, name, handler);
            }
            if (this.onPlaybackStart) {
                window.Events.off(window.playbackManager, 'playbackstart', this.onPlaybackStart);
                this.onPlaybackStart = null;
            }
        }
        this.managerHandlers = [];

        console.log('SystemMedia: inputPlugin destroyed and cleaned up');
    }
}

window._inputPlugin = inputPlugin;
})();
