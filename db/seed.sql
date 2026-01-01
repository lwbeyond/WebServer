USE webserver;

INSERT INTO problems(title, description, input_example, output_example)
VALUES
(
    'Hello World',
    'Output "Hello World".',
    '',
    'Hello World\n'
),
(
    'A + B',
    'Read two integers and output their sum.',
    '1 2\n',
    '3\n'
);

INSERT IGNORE INTO users(username, password_hash)
VALUES ('demo', '14129764434437544488');
