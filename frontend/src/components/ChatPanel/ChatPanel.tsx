// src/components/ChatPanel/ChatPanel.tsx
import { useEffect, useRef, useState } from 'react';
import { CHAT_REPLY_DELAY_MS } from '../../constants';
import { uid } from '../../utils/graph';
import type { ChatMessage, ChatPanelProps } from './ChatPanel.types';

export function ChatPanel({ open, onToggle }: ChatPanelProps) {
    const [messages, setMessages] = useState<ChatMessage[]>([]);
    const [input, setInput] = useState('');
    const [botTyping, setBotTyping] = useState(false);
    const listRef = useRef<HTMLDivElement>(null);
    const timersRef = useRef<number[]>([]);

    useEffect(() => {
        const el = listRef.current;
        if (!el) return;
        el.scrollTop = el.scrollHeight;
    }, [messages, botTyping]);

    useEffect(() => {
        return () => {
            timersRef.current.forEach((t) => window.clearTimeout(t));
        };
    }, []);

    const send = () => {
        const text = input.trim();
        if (!text) return;

        const meMsg: ChatMessage = {
            id: uid(),
            author: 'me',
            text,
            ts: Date.now(),
        };
        setMessages((prev) => [...prev, meMsg]);
        setInput('');
        setBotTyping(true);

        const timer = window.setTimeout(() => {
            const botMsg: ChatMessage = {
                id: uid(),
                                        author: 'bot',
                                        text: 'sorry :c',
                                        ts: Date.now(),
            };
            setMessages((prev) => [...prev, botMsg]);
            setBotTyping(false);
        }, CHAT_REPLY_DELAY_MS);
        timersRef.current.push(timer);
    };

    const onKeyDown = (e: React.KeyboardEvent<HTMLTextAreaElement>) => {
        if (e.key === 'Enter' && !e.shiftKey) {
            e.preventDefault();
            send();
        }
    };

    return (
        <aside className={`sidebar chat-panel ${open ? 'open' : 'closed'}`}>
        <button
        type="button"
        className="sidebar-handle"
        onClick={onToggle}
        title={open ? 'Свернуть чат' : 'Развернуть чат'}
        aria-label={open ? 'Свернуть чат' : 'Развернуть чат'}
        >
        <svg
        className="handle-icon"
        viewBox="0 0 24 24"
        width="20"
        height="20"
        fill="none"
        stroke="currentColor"
        strokeWidth="2"
        strokeLinecap="round"
        strokeLinejoin="round"
        >
        <path d="M21 15a2 2 0 0 1-2 2H7l-4 4V5a2 2 0 0 1 2-2h14a2 2 0 0 1 2 2z" />
        </svg>
        </button>

        <div className="sidebar-content chat-content">
        <div className="chat-header">
        <h2>Чат</h2>
        </div>
        <div className="chat-messages" ref={listRef}>
        {messages.length === 0 && (
            <p className="chat-placeholder">
            Напишите сообщение — ассистент пока отвечает заглушкой.
            </p>
        )}
        {messages.map((m) => (
            <div key={m.id} className={`chat-bubble chat-bubble-${m.author}`}>
            <div className="chat-bubble-text">{m.text}</div>
            </div>
        ))}
        {botTyping && (
            <div className="chat-bubble chat-bubble-bot chat-bubble-typing">
            <span className="dot" />
            <span className="dot" />
            <span className="dot" />
            </div>
        )}
        </div>
        <div className="chat-input-row">
        <textarea
        className="chat-input"
        placeholder="Введите сообщение…"
        value={input}
        onChange={(e) => setInput(e.target.value)}
        onKeyDown={onKeyDown}
        rows={2}
        />
        <button
        type="button"
        className="chat-send"
        onClick={send}
        disabled={!input.trim()}
        aria-label="Отправить"
        title="Отправить"
        >
        <svg
        viewBox="0 0 24 24"
        width="18"
        height="18"
        fill="none"
        stroke="currentColor"
        strokeWidth="2"
        strokeLinecap="round"
        strokeLinejoin="round"
        >
        <line x1="22" y1="2" x2="11" y2="13" />
        <polygon points="22 2 15 22 11 13 2 9 22 2" />
        </svg>
        </button>
        </div>
        </div>
        </aside>
    );
}
