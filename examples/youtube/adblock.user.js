(function () {
    if (!/(^|\.)youtube\.com$/.test(location.hostname)) return;
    var keys = ['adPlacements', 'adSlots', 'playerAds', 'adBreakHeartbeatParams'];
    function strip(data) {
        if (!data || typeof data !== 'object') return data;
        keys.forEach(function (key) { delete data[key]; });
        if (data.playerResponse) strip(data.playerResponse);
        return data;
    }
    var parse = JSON.parse;
    JSON.parse = function () { return strip(parse.apply(this, arguments)); };
    var initial;
    Object.defineProperty(window, 'ytInitialPlayerResponse', {
        configurable: true,
        get: function () { return initial; },
        set: function (value) { initial = strip(value); }
    });
    GM_addStyle('ytm-promoted-sparkles-web-renderer,ytm-promoted-video-renderer,ytm-companion-ad-renderer,ad-slot-renderer,ytm-ad-slot-renderer,.ad-container,.video-ads,ytd-ad-slot-renderer,#masthead-ad{display:none!important}');
    function skip() {
        var button = document.querySelector('.ytp-ad-skip-button,.ytp-ad-skip-button-modern,.ytp-skip-ad-button');
        if (button) button.click();
        var video = document.querySelector('.ad-showing video');
        if (video && video.duration) video.currentTime = video.duration;
    }
    setInterval(skip, 500);
})();
