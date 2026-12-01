# config/public-account.json

The account server address (`url`) and the **publishable** (anon) key (`key`) of the OkaySpace Supabase project.
Every build reads this one file at configure time and bakes the values into the launcher, editor and player, and the
release scripts and the password-reset page read the project address from it.

* **The publishable key is public by design.** It ends up inside every program we ship, so anyone can read it. It is
  not a secret and must never be confused with the `service_role` key or a management token (those never go in the repo).
* **What actually protects the data is Supabase row-level security (RLS).** Keep the RLS policies on every table correct;
  see `docs/sql/` and `docs/online/supabase-backend.md`.
* **To rotate the key:** create a new publishable key in the Supabase dashboard (Project Settings > API), edit `key` in
  this file, commit, then disable the old key. The next build uses the new one.
* **Overrides:** `cmake -DOKAY_DEFAULT_ACCOUNT_URL=... -DOKAY_DEFAULT_ACCOUNT_KEY=...` or environment variables of the
  same names win over the file; so do the optional GitHub repository variables of the same names in CI.
* If the file is missing or empty the build still works, without online features.
* Keep it plain JSON with exactly the two string fields; no other file holds these values.

# config/backend.json

Where each online service is served from while we move to AWS (docs/platform/okay_backend.md section 20): `storage`, `functions`,
`database` and `auth`, each `supabase` (the default), `aws` or `both` (the safe middle step: write to both, read AWS first with
Supabase as the fallback), and under `aws` the **public** names and addresses: `region`, `publicBucket`, `privateBucket`,
`avatarsBucket` and `cdn` (the CloudFront address). The outputs of `deploy/aws/okayspace.yaml` fill them in.

* **Never a key here.** AWS access keys are GitHub secrets (`AWS_ACCESS_KEY_ID`, `AWS_SECRET_ACCESS_KEY`) or environment variables
  on the owner's computer, nothing else.
* Every build bakes it in at configure time (only plain characters are accepted: letters, digits, `- . _ : /`). With every service
  on `supabase` and no AWS value nothing is baked, so the programs are exactly as before.
* For testing, `backend.json` in a user's config folder and `OKAY_BACKEND_STORAGE` / `_FUNCTIONS` / `_DATABASE` / `_AUTH` override it.
* `okay backend status` shows what is in force and checks that each provider answers.
