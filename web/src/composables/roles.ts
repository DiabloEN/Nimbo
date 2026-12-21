import { t } from '../i18n';
import type { Member, Role } from './useWorkspace';
export function nicknameColor(member?: Member) {
  return member?.nicknameColor && /^#[0-9a-f]{6}$/i.test(member.nicknameColor)
    ? member.nicknameColor
    : undefined;
}
export function validRoleColor(color: string) {
  if (!color) return true;
  if (!/^#[0-9a-f]{6}$/i.test(color)) return false;
  const linear = (component: number) => {
    const v = component / 255;
    return v <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4;
  };
  const rgb = Number.parseInt(color.slice(1), 16);
  const luminance =
    0.2126 * linear(rgb >> 16) + 0.7152 * linear((rgb >> 8) & 255) + 0.0722 * linear(rgb & 255);
  return (luminance + 0.05) / (linear(48) + 0.05) >= 4.5;
}
export const permissionLabels: Record<string, string> = {
  manage_server: 'Название, подпись и аватар сервера',
  manage_channels: 'Создание и изменение каналов',
  manage_chat: 'Удаление сообщений и временный запрет писать',
  move_members: 'Перенос участников между голосовыми каналами',
  kick_members: 'Выключение медиа и отключение участников',
  ban_members: 'Блокировка доступа к серверу',
  manage_roles: 'Создание и назначение ролей',
};
export function roleLabel(member: Member | undefined, roles: Role[]) {
  if (member?.role === 'owner') return roles.find((r) => r.id === 'owner')?.name || t('Owner');
  const ids = member?.roleIds ?? (member?.role === 'admin' ? ['admin'] : []);
  return (
    ids
      .map((id) => roles.find((r) => r.id === id)?.name)
      .filter(Boolean)
      .join(', ') ||
    roles.find((r) => r.id === 'member')?.name ||
    t('Member2')
  );
}
export function permitted(member: Member | undefined, permission: string) {
  return (
    !!member &&
    !member.blocked &&
    (member.role === 'owner' || !!member.permissions?.includes(permission))
  );
}
export function editableMember(actor: Member | undefined, target: Member) {
  return (
    !!actor &&
    actor.id !== target.id &&
    target.role !== 'owner' &&
    (actor.role === 'owner' || !permitted(target, 'manage_roles'))
  );
}
