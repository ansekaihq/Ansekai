-- First Check, If Not Exist Create Keyspace, Take it Automatically DataCenter
CREATE KEYSPACE anteiku WITH replication = {'class': 'NetworkTopologyStrategy', 'ge-1': 3};

-- First Check, If Not Exist Create Tables
CREATE TABLE staff 
(
    username TEXT, -- Username
    email TEXT, -- Email
    pp TEXT, -- Should Be '/pp/{random}', This Public Folder is In The Frontend
    password TEXT, -- Should Be Argon Encryption
    PRIMARY KEY (username)
);

CREATE TABLE settings
(
    key TEXT,
    value TEXT,
    created DATE,
    updated DATE,
    PRIMARY KEY (key)
);

CREATE TABLE logs 
(
    page TEXT,
    key TEXT,
    value TEXT,
    ip TEXT,
    user_agent TEXT,
    created DATE,
    PRIMARY KEY ((page), key)
);

CREATE TABLE plugins 
(
    id UUID,
    path TEXT,
    endpoint TEXT,
    name TEXT,
    description TEXT,
    pp TEXT,
    version TEXT,
    created DATE,
    updated DATE,
    authority TEXT,
    active INT,
    PRIMARY KEY ((path), id)
);

CREATE TABLE files
(
    plugin UUID,
    id UUID,
    name TEXT,
    upfolder UUID,
    is_folder BOOLEAN,
    created DATE,
    updated DATE,
    PRIMARY KEY ((plugin), id)
);

CREATE TABLE scripts 
(
    file UUID,
    content BLOB,
    created DATE,
    updated DATE,
    PRIMARY KEY (file)
);


CREATE TABLE tables 
(
    name TEXT,
    PRIMARY KEY (name)
);
