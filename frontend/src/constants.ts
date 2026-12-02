// src/constants.ts

// Максимум вершин, отображаемых на фронте.
// Если с бэкенда пришло больше — показываем первые N и уведомляем пользователя.
export const MAX_DISPLAYED_NODES = 128;

// Двойной клик: окно между кликами.
export const DOUBLE_CLICK_MS = 250;

// Задержка ответа чат-заглушки.
export const CHAT_REPLY_DELAY_MS = 400;

// Сколько висит всплывающее уведомление.
export const TOAST_DURATION_MS = 3000;

// Максимум сообществ, которые можно открыть двойным кликом за раз.
export const MAX_MULTI_OPEN_COMMUNITIES = 8;
