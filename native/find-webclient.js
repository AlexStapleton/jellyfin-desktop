async function tryConnect(server, attempt) {
    try {
        console.log("Checking connectivity to:", server);

        const resolvedUrl = await window.jmpCheckServerConnectivity(server);

        // The user may have cancelled while the check was still starting.
        if (connectionAttempt !== attempt) {
            return { success: false };
        }

        console.log("Server connectivity check passed");
        console.log("Resolved URL:", resolvedUrl);

        // Save original URL but navigate to fully-resolved redirect
        window.jmpInfo.settings.main.userWebClient = server;

        // Navigation will clean up handlers, but do it explicitly
        window.location = resolvedUrl;

        return { success: true };
    } catch (e) {
        console.error("Server connectivity check failed:", e);
        return { success: false, error: e && e.message ? e.message : '' };
    }
}

let connectionAttempt = null;
let slowConnectTimer = null;

// After this long, say the app is still trying, so a slow server does not look frozen.
const SlowConnectMs = 10000;

const conStatus = document.getElementById('status');
const address = document.getElementById('address');
const title = document.getElementById('title');
const spinner = document.getElementById('spinner');
const button = document.getElementById('connect-button');

const showStatus = (text, isError = false) => {
    conStatus.textContent = text || '';
    conStatus.className = isError ? 'error' : '';
    conStatus.style.display = text ? 'block' : 'none';
};

const restoreForm = () => {
    connectionAttempt = null;
    clearTimeout(slowConnectTimer);
    title.textContent = title.getAttribute('data-original-text') || 'Server Address';
    title.style.visibility = 'visible';
    address.classList.remove('connecting');
    address.style.display = '';
    address.style.visibility = 'visible';
    address.disabled = false;
    spinner.style.display = 'none';
    button.classList.remove('cancel');
    button.textContent = button.getAttribute('data-original-text') || 'Connect';
    button.style.visibility = 'visible';
    document.removeEventListener('keydown', cancelOnEscape);
    showStatus('');
    updateButtonState();
    address.focus();
};

const updateButtonState = () => {
    const hasValue = address.value.trim().length > 0;

    if (!connectionAttempt) {
        button.disabled = !hasValue;
    }
};

const cancelOnEscape = (e) => {
    if (connectionAttempt && e.key === 'Escape') {
        cancelConnection();
    }
};

const startConnecting = async (server) => {
    if (connectionAttempt) {
        return;
    }

    server = (server || address.value).trim();
    if (!server) {
        return;
    }
    if (!/^https?:\/\//i.test(server)) {
        server = 'http://' + server;
    }
    address.value = server;

    const attempt = Symbol();
    connectionAttempt = attempt;
    title.textContent = '';
    title.style.visibility = 'hidden';
    address.classList.add('connecting');
    address.style.display = 'none';
    address.style.visibility = 'hidden';
    address.disabled = true;
    spinner.style.display = 'block';
    button.classList.add('cancel');
    button.textContent = window.cancelButtonText || 'Cancel';
    button.disabled = false;
    button.style.visibility = 'visible';
    button.focus();
    document.addEventListener('keydown', cancelOnEscape);
    const connectingText = (window.connectingText || 'Connecting to') + ' ' + server + '…';
    showStatus(connectingText);
    clearTimeout(slowConnectTimer);
    slowConnectTimer = setTimeout(() => {
        if (connectionAttempt === attempt) {
            showStatus(connectingText + '\nStill trying. The server may be slow to answer, '
                       + 'or the address may be wrong.');
        }
    }, SlowConnectMs);

    const result = await tryConnect(server, attempt);

    if (result.success) {
        return;
    }

    // An older completion must not reset the form for a new connection.
    if (connectionAttempt !== attempt) {
        return;
    }

    // The address box shows the server again, so the message does not repeat it.
    restoreForm();
    const failedText = window.connectFailedText || 'Unable to connect to the server.';
    showStatus(failedText + (result.error ? '\n' + result.error : ''), true);
};

const cancelConnection = () => {
    if (!connectionAttempt) return;

    console.log("Cancelling connection");
    connectionAttempt = null;

    // Cancel C++ connectivity check and abort JS promise
    if (window.api && window.api.system) {
        window.api.system.cancelServerConnectivity();
    }
    if (window.jmpCheckServerConnectivity.abort) {
        window.jmpCheckServerConnectivity.abort();
    }

    restoreForm();
};

// Button click handler
document.getElementById('connect-button').addEventListener('click', (e) => {
    e.preventDefault();
    e.stopPropagation();

    if (connectionAttempt) {
        cancelConnection();
    } else if (!e.target.disabled) {
        startConnecting();
    }
});

// Form submit handler
document.getElementById('connect-form').addEventListener('submit', (e) => {
    e.preventDefault();
    if (!connectionAttempt) {
        startConnecting();
    }
});

// Input change handler
document.getElementById('address').addEventListener('input', updateButtonState);


// Enter key handler
document.addEventListener('keydown', (e) => {
    // The button handles its own Enter activation.
    if (e.target === button) {
        return;
    }

    if (e.key === 'Enter' && !connectionAttempt && !address.disabled && address.value.trim()) {
        e.preventDefault();
        startConnecting();
    }
});

// Auto-connect on load
(async () => {
    console.log('Auto-connect: starting');

    // jmpInfo.settings starts as a snapshot (the cached user script, or this page's
    // sessionStorage), which still holds the old server after "Reset Saved Server".
    // initCompleted replaces it with the native values, so wait for it. The timeout
    // keeps the chooser usable if the web channel never comes up.
    if (window.initCompleted) {
        await Promise.race([
            window.initCompleted,
            new Promise(resolve => setTimeout(resolve, 3000))
        ]);
    }

    if (connectionAttempt) {
        return; // the user started connecting while we waited
    }

    const savedServer = window.jmpInfo?.settings?.main?.userWebClient;
    console.log('Auto-connect: savedServer =', savedServer);

    if (savedServer) {
        console.log('Auto-connect: checking saved server', savedServer);
        address.value = savedServer;
        startConnecting(savedServer);
    } else {
        restoreForm();
    }
})();
