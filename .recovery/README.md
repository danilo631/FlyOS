# Fly OS source recovery

Temporary staging directory for the complete `0.11.0-dev` source snapshot. The archive is split into base64 parts so GitHub can store it through the connected repository API. The workflow added after the final part reconstructs the original source tree and removes this directory.
