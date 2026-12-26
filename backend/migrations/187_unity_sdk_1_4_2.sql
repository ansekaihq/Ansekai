-- The Unity page installs the package of 1.4.2, whose connections carry a call only after the server answered on them
UPDATE docs SET body = replace(body, '#upm/v1.4.0', '#upm/v1.4.2') WHERE slug = 'unity-sdk';
