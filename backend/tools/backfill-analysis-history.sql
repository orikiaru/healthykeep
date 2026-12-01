-- Older cache rows contain the answer and member fingerprint only.
INSERT INTO analysis_history (member,fingerprint,title,provider,scope,through_day,context_day,created_at)
SELECT s.member,s.fingerprint,'早期分析记录','','legacy','','',0
FROM summaries s
LEFT JOIN analysis_history h ON h.member=s.member AND h.fingerprint=s.fingerprint
WHERE h.id IS NULL
ON DUPLICATE KEY UPDATE id=analysis_history.id;
