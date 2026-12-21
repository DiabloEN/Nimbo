import { describe, expect, it } from 'vitest';
import { nicknameColor, validRoleColor } from './roles';
import type { Member } from './useWorkspace';

describe('role nickname colors', () => {
  it('accepts the default and visible hex colors, and rejects invalid or low contrast colors', () => {
    for (const color of ['', '#ffd070', '#aaffaa', '#87CEEB', '#ffffff'])
      expect(validRoleColor(color)).toBe(true);
    for (const color of ['#303030', '#000000', '#ff0000', '#abc', '#ffffff;', 'white'])
      expect(validRoleColor(color)).toBe(false);
  });

  it('uses the server-selected color and preserves the normal style for old or invalid data', () => {
    const member: Member = { id: 'member', name: 'Member', role: 'member' };
    expect(nicknameColor(member)).toBeUndefined();
    expect(nicknameColor(undefined)).toBeUndefined();
    expect(nicknameColor({ ...member, nicknameColor: '#87ceeb' })).toBe('#87ceeb');
    expect(nicknameColor({ ...member, nicknameColor: 'bad' })).toBeUndefined();
  });
});
