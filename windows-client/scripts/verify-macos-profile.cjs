// Independently verify the macOS export against the published .nimbo crypto format.
// This file consumes only the synthetic fixture written by macos_profile_tests.
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const p = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'));
assert.equal(p.format, 'nimbo-encrypted-profile');
assert.equal(p.iterations, 600000);
assert.equal(p.cipher, 'AES-256-GCM');
const key = crypto.pbkdf2Sync('пароль-🔑-test', Buffer.from(p.salt, 'base64'), 600000, 32, 'sha256');
const encrypted = Buffer.from(p.data, 'base64');
const decipher = crypto.createDecipheriv('aes-256-gcm', key, Buffer.from(p.iv, 'base64'));
decipher.setAAD(Buffer.from('nimbo-encrypted-profile:v1:PBKDF2-SHA256:600000:AES-256-GCM'));
decipher.setAuthTag(encrypted.subarray(-16));
const profile = JSON.parse(Buffer.concat([decipher.update(encrypted.subarray(0, -16)), decipher.final()]).toString('utf8'));
assert.equal(profile.format, 'nimbo-profile');
assert.equal(profile.name, 'Mac ↔ Windows');
console.log('PASS: independently decrypted macOS .nimbo export (AES-256-GCM, PBKDF2-SHA256, Unicode password).');
