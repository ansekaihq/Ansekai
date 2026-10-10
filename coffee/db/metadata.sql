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