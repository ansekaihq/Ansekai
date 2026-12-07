-- The Unity package 1.0.2: the tag to install, and the Tasks a closing client cancels
UPDATE docs SET body = replace(replace(body,
    '#upm/v1.0.1',
    '#upm/v1.0.2'),
    'and a token that is cancelled before the call throws `OperationCanceledException`.',
    'and a token that is cancelled before the call throws `OperationCanceledException`. A client that closes, like when its `AnsekaiBehaviour` goes with a scene, cancels the Tasks still waiting on it, so an `await` throws `OperationCanceledException` instead of waiting forever.')
WHERE slug = 'unity-sdk';
