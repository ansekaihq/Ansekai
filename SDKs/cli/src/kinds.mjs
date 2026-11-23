// The three kinds of server code and the calls of each, the panel names them a little differently

export const kinds = {
  plugins: {
    label: "plugin",
    list: (game) => `/api/game/plugins?id=${game}`,
    listed: (answer) => answer.plugins,
    detail: (game, id) => `/api/game/plugin?id=${game}&pluginId=${id}`,
    detailed: (answer) => answer.plugin,
    idField: "pluginId",
    create: "/api/game/plugins/create",
    save: "/api/game/plugins/save",
    publish: "/api/game/plugins/publish",
    settings: [], // A plugin has its settings on its module, the panel changes them
    createOnly: [],
  },
  rooms: {
    label: "room template",
    list: (game) => `/api/game/rooms?id=${game}`,
    listed: (answer) => answer.templates,
    detail: (game, id) => `/api/game/room-template?id=${game}&templateId=${id}`,
    detailed: (answer) => answer.template,
    idField: "templateId",
    create: "/api/game/rooms/templates/create",
    save: "/api/game/rooms/templates/save",
    publish: "/api/game/rooms/templates/publish",
    settings: ["tickRate", "maxPlayers", "emptyClose", "lifetime", "matchSize", "matchWait", "playersOpen"],
    createOnly: [],
  },
  loops: {
    label: "loop",
    list: (game) => `/api/game/loops?id=${game}`,
    listed: (answer) => answer.loops,
    detail: (game, id) => `/api/game/loop?id=${game}&loopId=${id}`,
    detailed: (answer) => answer.loop,
    idField: "loopId",
    create: "/api/game/loops/create",
    save: "/api/game/loops/save",
    publish: "/api/game/loops/publish",
    settings: ["tickRate"],
    createOnly: ["tickRate"], // The rate of a running loop changes on the panel, a save keeps it
  },
};

export const kindNames = Object.keys(kinds);
