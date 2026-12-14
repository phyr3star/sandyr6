cd /home/alia/Documents/Repos/sandy_r6/dev-branch

OPENAI_API_BASE=http://127.0.0.1:8080/v1 \
  OPENAI_API_KEY=local-sandyr6 \
  aider \
  --model openai/sandyr6-2b-8k \
  --model-metadata-file ~/.aider.model.metadata.json \
  --map-tokens 0 \
  --edit-format whole \
  --no-auto-commits \
  --read docs/AI_MAP.md
