'use strict';
'require view';

return view.extend({
    load: function() {
        return import(L.resource('e5-remote/panel.mjs'));
    },

    render: function() {
        const panel = E('e5-remote');
        panel.connectDevice = async signal => {
            const response = await fetch(L.url('admin/modem/remote/connect'), {
                method: 'POST', body: new URLSearchParams({ token: L.env.token }), signal
            });
            if (!response.ok) throw new Error('LuCI HTTP ' + response.status);
            return response.json();
        };
        return panel;
    },

    handleSaveApply: null,
    handleSave: null,
    handleReset: null
});
