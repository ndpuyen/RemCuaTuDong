module.exports = {
    uiHost: '127.0.0.1',
    flowFile: 'flows.json',
    contextStorage: {default: {module: 'localfilesystem', config: {flushInterval: 1}}},
    logging: {console: {level: 'info', metrics: false, audit: false}}
};
