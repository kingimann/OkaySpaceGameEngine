# AWS set-up (owner steps, internal)

What this is for: round 1 of the move to AWS, file storage (design: `docs/platform/okay_backend.md` section 20). Nothing changes for
players until step 6. Every step can be undone by setting the switch back to `supabase`.

1. **Make an AWS account** at aws.amazon.com. Turn on multi-factor sign-in for the root user, and set a budget alert
   (Billing > Budgets, for example 5 US dollars a month) so a surprise bill cannot happen quietly.
2. **Make the storage in one go.** In the AWS console pick a region (for example `us-east-1`), open CloudFormation > Create stack >
   "Upload a template file", choose `deploy/aws/okayspace.yaml`, name the stack `okayspace`, tick "I acknowledge that AWS
   CloudFormation might create IAM resources", and create it. It takes about 5 minutes (CloudFront is the slow part).
3. **Tell Claude the outputs.** The stack's Outputs tab has `BackendJson`. Paste it in chat (these are public names and addresses,
   not secrets); Claude puts them in `config/backend.json` in a PR. The switches stay `supabase`.
4. **Give CI its key.** IAM > Users > `okayspace-publish` > Security credentials > Create access key ("Application running outside
   AWS"). Put the two values in GitHub: Settings > Secrets and variables > Actions > New repository secret, named
   `AWS_ACCESS_KEY_ID` and `AWS_SECRET_ACCESS_KEY`. Never paste a key in chat. From the next test build on, every release and test
   build file goes to Supabase and to S3.
5. **Copy what is already on Supabase** (on your own computer, when you like; it can be stopped and run again):
   make an access key for `okayspace-migrate` the same way, then in a terminal set `AWS_ACCESS_KEY_ID`, `AWS_SECRET_ACCESS_KEY` and
   `SUPABASE_SERVICE_KEY` (Supabase > Project Settings > API) and run
   `okay backend migrate storage --from supabase --to aws --dry-run`, then the same without `--dry-run`. It never deletes anything
   on Supabase and checks every copy. Delete the `okayspace-migrate` key afterwards.
6. **Flip storage to `both`.** Tell Claude "storage both". The programs then read files from AWS first, falling back to Supabase.
   Players' own uploads (chat pictures, avatars) keep going to Supabase and reach AWS only once the `storage-presign` server
   function exists (round 2 of the move); until then run step 5 again now and then. `okay backend status` shows each service and
   whether it answers.
7. **Going back** at any time: tell Claude "storage supabase" (one line in `config/backend.json`). Supabase still has every file.

Rough cost (AWS's public price pages, read 2026-12-01): CloudFront's page offers a $0 a month "Free" flat-rate plan with 1 million
requests and 100 GB of data out a month (paid plans above it); S3 Standard storage is about 0.023 US dollars per GB a month in us-east-1
(the S3 page fills its prices in with a script that could not be read here, so that figure is the last known one: check it). A few GB of
releases with modest downloads should stay within the free plan or a few dollars a month. Section 20 of the design has the other
services' prices.
