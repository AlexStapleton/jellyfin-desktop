window.jmpCheckServerConnectivity = (() => {
    let activeController = null;

    const checkFunc = async function(url) {
        // Abort any in-progress check
        if (activeController) {
            activeController.abort();
        }

        // Create the controller first, so a cancel while the web channel is
        // still coming up also ends this check.
        const controller = new AbortController();
        activeController = controller;
        const aborted = new Promise((resolve, reject) => {
            controller.signal.addEventListener('abort', () => reject(new Error('Connection cancelled')));
        });
        aborted.catch(() => {});

        let timer = null;
        const api = await Promise.race([
            window.apiPromise || new Promise(() => {}),
            aborted,
            new Promise((resolve, reject) => {
                timer = setTimeout(() => reject(new Error('WebChannel not available')), 5000);
            })
        ]).finally(() => clearTimeout(timer));

        return new Promise((resolve, reject) => {
            // Handle abort
            controller.signal.addEventListener('abort', () => {
                if (handler) {
                    api.system.serverConnectivityResult.disconnect(handler);
                }
                reject(new Error('Connection cancelled'));
            });

            let handler = (resultUrl, success, result) => {
                if (resultUrl === url && !controller.signal.aborted) {
                    api.system.serverConnectivityResult.disconnect(handler);
                    handler = null;
                    if (activeController === controller) {
                        activeController = null;
                    }
                    if (success) {
                        resolve(result);
                    } else {
                        reject(new Error(result || 'Connection failed'));
                    }
                }
            };

            api.system.serverConnectivityResult.connect(handler);
            api.system.checkServerConnectivity(url);
        });
    };

    // Expose abort function for cancellation
    checkFunc.abort = () => {
        if (activeController) {
            activeController.abort();
            activeController = null;
        }
    };

    return checkFunc;
})();
